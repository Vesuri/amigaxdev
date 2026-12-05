/* INT 21h: the DOS 5 services of the common set, and those a port enables beyond it
 * (port.h RT_DOS_*), with the register results of the DOSBox-X reference (a port's host
 * harness checks them against its traced service log). Files are platform files. */
#include "runtime.h"
#include "platform.h"

#define HANDLES 20
#define FILES 16
#define FIRST_FILE_SFT 3        /* reference: SFT 0-2 are AUX, CON, PRN */
#define CON_SFT 1
#if RT_DOS_EMM_DEVICE
/* The EMS driver's character device EMMXXXX0, open in an SFT entry like a file (an EMS
 * check: open, IOCTL 4400h and 4407h, close) */
#define EMM_DEVICE (-2)
#endif
#if RT_DOS_DEVICE_REFS
/* The device SFTs' reference counts (AUX, CON, PRN) at the entry, from the port: a close of
 * a device handle answers AL = the count before it */
static const uint8_t device_refs_at_start[FIRST_FILE_SFT] = RT_DOS_DEVICE_REFS_AT_START;
static uint8_t device_refs[FIRST_FILE_SFT];
#endif

RT_ALIGNED static int32_t file_of_sft[FILES];   /* platform handle per SFT entry, -1 free */
enum file_action { FILE_NONE, FILE_READ, FILE_WRITE };
RT_ALIGNED static uint8_t file_action[FILES], file_stamped[FILES];
RT_ALIGNED static uint16_t file_time[FILES], file_date[FILES];
RT_ALIGNED static uint32_t dos_calendar; /* year:16, month:8, day:8; cached by DOS */
static uint32_t dos_centiseconds(void);

static void stamp_file(uint8_t sft)
{
    if (!file_stamped[sft]) {
        /* Original reads the cached date before reading time (which consumes
         * the BIOS midnight count), and retains this stamp across later writes. */
        uint32_t date = dos_calendar;
        uint32_t t = dos_centiseconds() / 100;
        file_date[sft] = (uint16_t)((((date >> 16) - 1980) & 127) << 9 |
                                  ((date >> 8) & 255) << 5 | (date & 255));
        file_time[sft] = (uint16_t)((t / 3600 % 24) << 11 |
                                  (t / 60 % 60) << 5 | (t % 60) / 2);
        file_stamped[sft] = 1;
#if RT_DOS_STAMP_SP
        /* DOSBox-X takes the stamp with INT 21h AH=2Ah and 2Ch from its own stub, nested on
         * the call's INT frame (LocalFile::UpdateLocalDateTime): DOS saves that SS:SP, one
         * frame below the call's. */
        wr16(lin(rt_psp(), 0) + 0x2e, (uint16_t)(rt_r.sp - 6 - 6 - 18));
#endif
    }
}

static uint16_t dta_seg, dta_off = 0x80;  /* AH=1Ah; reference: PSP:80h at start */
/* DOSBox DOS swappable data area (the port's RT_DOS_SDA). */
#define DOS_SDA RT_DOS_SDA
#define SDA_DTA 0x0cu
static void set_dta(uint16_t seg, uint16_t off)
{
    dta_seg = seg;
    dta_off = off;
    wr16(DOS_SDA + SDA_DTA, off);
    wr16(DOS_SDA + SDA_DTA + 2, seg);
}

/* DOSBox's search slots are independent of the DTA and its pattern. */
#define SEARCH_SLOTS 2048
#if RT_DOS_DIR_ENTRIES
struct search_name { struct search_name *next; char name[13]; uint8_t dir; };
#else
struct search_name { struct search_name *next; char name[13]; };
#endif
RT_ALIGNED static struct { char directory[80]; struct search_name *remaining; uint8_t active; } searches[SEARCH_SLOTS];
static uint16_t next_search;

static void search_free(uint16_t slot)
{
    struct search_name *p = searches[slot].remaining;
    while (p) {
        struct search_name *next = p->next;
        plat_free(p);
        p = next;
    }
    searches[slot].remaining = 0;
    searches[slot].active = 0;
}

void rt_dos_close(void)
{
    for (int k = 0; k < SEARCH_SLOTS; ++k) search_free(k);
}

static int name_order(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return (uint8_t)*a - (uint8_t)*b;
}

#if RT_DOS_DIR_ENTRIES
/* DOSBox's FindFirst order (drive_cache.cpp SortByDirName): directories first,
 * then by name. */
static int entry_order(const struct search_name *a, const struct search_name *b)
{
    return a->dir != b->dir ? b->dir - a->dir : name_order(a->name, b->name);
}

static void search_insert(uint16_t slot, struct search_name *p)
{
    struct search_name **link = &searches[slot].remaining;
    while (*link && entry_order(*link, p) < 0) link = &(*link)->next;
    p->next = *link;
    *link = p;
}
#endif

static void search_snapshot(uint16_t slot)
{
    const char *dir = searches[slot].directory;
    int32_t bytes = plat_dir_names(dir, 0, 0);
    char *names = bytes > 0 ? plat_alloc((uint32_t)bytes) : 0;
    if (bytes > 0 && (!names || plat_dir_names(dir, names, (uint32_t)bytes) != bytes)) {
        rt_stop("directory snapshot", slot, (uint32_t)bytes);
    }
#if RT_DOS_DIR_ENTRIES
    /* the game directory is a DOS subdirectory (C:\RT_PORT_DIR): DOSBox's host
     * directory read gives its "." and ".." entries */
    static const char *const dots[] = {".", ".."};
    for (int d = 0; d < 2; ++d) {
        struct search_name *p = plat_alloc(sizeof *p);
        if (!p) rt_stop("directory snapshot allocation", slot, 0);
        for (int k = 0; (p->name[k] = dots[d][k]) != 0; ++k) {}
        p->dir = 1;
        search_insert(slot, p);
    }
#endif
    for (int32_t at = 0; at < bytes;) {
        struct search_name *p = plat_alloc(sizeof *p);
        if (!p) rt_stop("directory snapshot allocation", slot, (uint32_t)at);
        int k = 0;
        do {
            char c = names[at++];
            p->name[k] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
        } while (p->name[k++]);
#if RT_DOS_DIR_ENTRIES
        p->dir = k >= 2 && p->name[k - 2] == '/';  /* plat_dir_names marks a directory */
        if (p->dir) p->name[k - 2] = 0;
        search_insert(slot, p);
#else
        struct search_name **link = &searches[slot].remaining;
        while (*link && name_order((*link)->name, p->name) < 0) link = &(*link)->next;
        p->next = *link;
        *link = p;
#endif
    }
    if (names) plat_free(names);
}

/* Names are snapshotted; as DOSBox, a FindNext matches the name first and
 * then reads the surviving file's metadata. New files cannot enter a search
 * already in progress. With RT_DOS_DIR_ENTRIES: 1 a file, 2 a directory, 0 none left. */
static int search_next(uint16_t slot, char *name)
{
    struct search_name *p = searches[slot].remaining;
    if (!p) return 0;
    searches[slot].remaining = p->next;
    for (int k = 0;; ++k) { name[k] = p->name[k]; if (!name[k]) break; }
#if RT_DOS_DIR_ENTRIES
    int kind = p->dir ? 2 : 1;
    plat_free(p);
    return kind;
#else
    plat_free(p);
    return 1;
#endif
}

uint16_t rt_psp(void)
{
    return (uint16_t)load_segment - 0x10;
}

void rt_dos_init(void)
{
    for (uint32_t i = 0; i < 28; ++i) wr8(DOS_SDA + i, 0);
    wr8(DOS_SDA + 2, 0xff);     /* no critical-error drive */
    wr16(DOS_SDA + 0x10, rt_psp());
    wr8(DOS_SDA + 0x16, 2);     /* current drive C: */
    set_dta(rt_psp(), 0x80);
    next_search = 0;
    rt_dos_close();
    dos_calendar = plat_calendar_date();
    for (int k = 0; k < FILES; ++k) {
        file_of_sft[k] = -1;
    }
#if RT_DOS_DEVICE_REFS
    for (int k = 0; k < FIRST_FILE_SFT; ++k) {
        device_refs[k] = device_refs_at_start[k];
    }
#endif
}

static uint32_t jft(uint16_t handle)
{
    return lin(rt_psp(), 0x18) + handle;
}

#if RT_DOS_EMM_DEVICE && !RT_DOS_EMM_INFO
/* On EMMXXXX0 only open, IOCTL 4407h and close are modelled. */
static int emm_device(uint16_t handle)
{
    if (handle >= HANDLES) {
        return 0;
    }
    uint8_t sft = rd8(jft(handle));
    return sft < FILES && sft >= FIRST_FILE_SFT && file_of_sft[sft] == EMM_DEVICE;
}

static int32_t file_of(uint16_t handle)
{
    if (handle >= HANDLES) {
        return -1;
    }
    if (emm_device(handle)) {
        rt_stop("EMMXXXX0 handle used other than for IOCTL output status or close", handle, 0);
    }
    uint8_t sft = rd8(jft(handle));
    return sft < FILES && sft >= FIRST_FILE_SFT ? file_of_sft[sft] : -1;
}
#else
#if RT_DOS_EMM_DEVICE
static int32_t sft_file(uint16_t handle)
#else
static int32_t file_of(uint16_t handle)
#endif
{
    if (handle >= HANDLES) {
        return -1;
    }
    uint8_t sft = rd8(jft(handle));
    return sft < FILES && sft >= FIRST_FILE_SFT ? file_of_sft[sft] : -1;
}
#endif

#if RT_DOS_EMM_DEVICE && RT_DOS_EMM_INFO
static int emm_device(uint16_t handle)
{
    return sft_file(handle) == EMM_DEVICE;
}

/* The platform file of a handle, -1 if none; on EMMXXXX0 only open, IOCTL and close
 * are modelled. */
static int32_t file_of(uint16_t handle)
{
    if (emm_device(handle)) {
        rt_stop("file operation on EMMXXXX0", handle, AH(rt_r.ax));
    }
    return sft_file(handle);
}
#endif

static void fail(uint16_t code)
{
    rt_r.ax = code;
    set_cf(1);
}

#if RT_DOS_GAME_DIR && RT_DOS_CURRENT_DIR
/* The platform's file root is the game directory C:\RT_PORT_DIR, the guest's
 * directory at the launch; AH=3Bh changes the current one.
 * "C:\RT_PORT_DIR\DIR\NAME.EXT" -> "DIR/NAME.EXT" and "NAME.EXT" -> the
 * current directory's, upper case. Another drive, an absolute path outside the
 * game directory and "." or ".." components stop; with RT_DOS_DOT_PATHS a "."
 * component is dropped and ".." drops the one before it (".." above the game
 * directory and a name that starts with "." still stop). */
RT_ALIGNED static char current_dir[64];    /* "" (the game directory) or "DIR" */

static void path_of(uint32_t a, char *out, int size)
{
    static const char game[] = RT_PORT_DIR;
    int n = 0;
    if (rd8(a) && rd8(a + 1) == ':') {
        if ((rd8(a) | 0x20) != 'c') {
            rt_stop("path on another drive than C:", rd8(a), 0);
        }
        a += 2;
    }
    if (rd8(a) == '\\' || rd8(a) == '/') {
        ++a;
        for (int k = 0; game[k]; ++k, ++a) {
            uint8_t c = rd8(a);
            if ((c >= 'a' && c <= 'z' ? c - 32 : c) != game[k]) {
                rt_stop("absolute path outside C:\\" RT_PORT_DIR, rd8(a), (uint32_t)k);
            }
        }
        if (rd8(a) == '\\' || rd8(a) == '/') {
            ++a;
        } else if (rd8(a)) {
            rt_stop("absolute path outside C:\\" RT_PORT_DIR, rd8(a), (uint32_t)(sizeof game - 1));
        }
    } else {
        for (const char *c = current_dir; *c && n < size - 2; ++c) {
            out[n++] = *c;
        }
        if (n) {
            out[n++] = '/';
        }
    }
#if RT_DOS_DOT_PATHS
    for (uint8_t c; (c = rd8(a)) != 0 && n < size - 1; ++a) {
        if (c == '.' && (n == 0 || out[n - 1] == '/')) {
            uint8_t up = rd8(a + 1) == '.';
            uint8_t end = rd8(a + 1 + up);
            if (end != 0 && end != '\\' && end != '/') {
                rt_stop("path component starting with .", rd8(a + 1), 0);
            }
            if (up) {
                if (n == 0) {
                    rt_stop("absolute path outside C:\\" RT_PORT_DIR, '.', 0);
                }
                for (--n; n && out[n - 1] != '/'; --n) {
                }
            }
            a += up + (end != 0);
            continue;
        }
        out[n++] = c == '\\' ? '/' : (c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c;
    }
    if (n && out[n - 1] == '/') {
        --n;
    }
#else
    int start = n;
    for (uint8_t c; (c = rd8(a)) != 0 && n < size - 1; ++a) {
        if (c == '.' && (n == start || out[n - 1] == '/')) {
            rt_stop("path component . or ..", rd8(a + 1), 0);
        }
        out[n++] = c == '\\' ? '/' : (c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c;
    }
#endif
    out[n] = 0;
}
#elif RT_DOS_GAME_DIR
/* The platform's file root is the game directory, the guest's current directory
 * C:\RT_PORT_DIR (no current directory of its own: RT_DOS_CURRENT_DIR 0):
 * "C:\RT_PORT_DIR\DIR\NAME.EXT" and "DIR\NAME.EXT" -> "DIR/NAME.EXT", upper case.
 * Another drive and an absolute path elsewhere stop (its letters compared with
 * bit 5 clear: a game directory of letters); components are not checked. */
static void path_of(uint32_t a, char *out, int size)
{
    static const char game[] = RT_PORT_DIR;
    int n = 0;
    if (rd8(a) && rd8(a + 1) == ':') {
        if ((rd8(a) | 0x20) != 'c') {
            rt_stop("path on another drive than C:", rd8(a), 0);
        }
        a += 2;
    }
    if (rd8(a) == '\\' || rd8(a) == '/') {
        ++a;
        for (int k = 0; game[k]; ++k, ++a) {
            if ((rd8(a) & 0xdf) != game[k]) {
                rt_stop("absolute path outside C:\\" RT_PORT_DIR, rd8(a), (uint32_t)k);
            }
        }
        if (rd8(a) != '\\' && rd8(a) != '/') {
            rt_stop("absolute path outside C:\\" RT_PORT_DIR, rd8(a), (uint32_t)(sizeof game - 1));
        }
        ++a;
    }
    for (uint8_t c; (c = rd8(a)) != 0 && n < size - 1; ++a) {
        out[n++] = c == '\\' ? '/' : (c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c;
    }
    out[n] = 0;
}
#else
/* "C:\DIR\NAME.EXT" -> "DIR/NAME.EXT", upper case: the drive and the leading separators
 * dropped, the path relative to the platform's file root (no current directory) */
static void path_of(uint32_t a, char *out, int size)
{
    int n = 0;
    if (rd8(a) && rd8(a + 1) == ':') {
        a += 2;
    }
    while (rd8(a) == '\\' || rd8(a) == '/') {
        ++a;
    }
    for (uint8_t c; (c = rd8(a)) != 0 && n < size - 1; ++a) {
        out[n++] = c == '\\' ? '/' : (c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c;
    }
    out[n] = 0;
}
#endif

#if RT_DOS_GAME_DIR && RT_DOS_CURRENT_DIR
/* AH=3Bh: the current directory DS:DX, a directory that holds files (the
 * platform lists an empty and a missing one alike: either stops); AX = 0 as
 * the reference's. */
static void change_dir(void)
{
    char path[sizeof current_dir];
    path_of(lin(G_DS, rt_r.dx), path, sizeof path);
    if (plat_dir_names(path, 0, 0) <= 0) {
        rt_stop("directory change to an empty or missing directory", 0, 0);
    }
    for (uint32_t k = 0; k < sizeof path; ++k) {
        current_dir[k] = path[k];
    }
    rt_r.ax = 0;
    set_cf(0);
}
#endif

#if RT_DOS_MAKE_DIR
/* AH=39h. As DOSBox-X: made, AX = 0005h ("ax destroyed") and CF clear; an
 * existing file or directory, error 5 (DOS_MakeDir's access denied). A
 * directory the platform cannot make stops. */
static void make_dir(void)
{
    char path[64];
    struct plat_file_info info;
    path_of(lin(G_DS, rt_r.dx), path, sizeof path);
    if (plat_file_info(path, &info) >= 0) {
        fail(5);
        return;
    }
    if (plat_make_dir(path) < 0) {
        rt_stop("directory creation failed", 0, 0);
    }
    rt_r.ax = 0x0005;
    set_cf(0);
}
#endif

#if RT_DOS_DISK_FREE
/* AH=36h: the free space of drive DL (0 the default, 3 C:) as the reference's
 * drive answers (port_config.h RT_DRIVE_*). */
static void disk_free(void)
{
    uint8_t drive = (uint8_t)rt_r.dx;
    if (drive != 0 && drive != 3) {
        rt_stop("free space of another drive than C:", drive, 0);
    }
    rt_r.ax = RT_DRIVE_CLUSTER_SECTORS;
    rt_r.bx = RT_DRIVE_FREE_CLUSTERS;
    rt_r.cx = RT_DRIVE_SECTOR_BYTES;
    rt_r.dx = RT_DRIVE_CLUSTERS;
}
#endif

#if RT_DOS_GET_DIR && RT_DOS_CURRENT_DIR
/* AH=47h: the current directory of drive DL (0 the default, 3 C:) at DS:SI
 * without the drive and the leading backslash, the game directory or it and
 * "\\DIR"; AX = 0100h as the reference answers. */
static void get_dir(void)
{
    uint8_t drive = (uint8_t)rt_r.dx;
    if (drive != 0 && drive != 3) {
        rt_stop("current directory of another drive than C:", drive, 0);
    }
    uint32_t a = lin(G_DS, rt_r.si);
    /* the game directory's name, up to 8 characters, as constant stores */
#define DIR_CHAR(k) if (sizeof RT_PORT_DIR > (k) + 1) wr8(a++, (uint8_t)RT_PORT_DIR[k])
    DIR_CHAR(0); DIR_CHAR(1); DIR_CHAR(2); DIR_CHAR(3);
    DIR_CHAR(4); DIR_CHAR(5); DIR_CHAR(6); DIR_CHAR(7);
#undef DIR_CHAR
    if (current_dir[0]) {
        wr8(a++, '\\');
        for (const char *c = current_dir; *c; ++c) {
            wr8(a++, *c == '/' ? '\\' : (uint8_t)*c);
        }
    }
    wr8(a, 0);
    rt_r.ax = 0x0100;
    set_cf(0);
}
#endif

/* A free handle and SFT entry for platform file f (AX = handle), else error 4. */
static void install(int32_t f)
{
    uint16_t h = 0;
    while (h < HANDLES && rd8(jft(h)) != 0xff) {
        ++h;
    }
    uint8_t sft = FIRST_FILE_SFT;
#if RT_DOS_EMM_HOLDS_SFT
    while (sft < FILES && file_of_sft[sft] != -1) {     /* an open EMMXXXX0 holds its entry */
#else
    while (sft < FILES && file_of_sft[sft] >= 0) {
#endif
        ++sft;
    }
    if (h == HANDLES || sft == FILES) {
#if RT_DOS_EMM_DEVICE
        if (f >= 0) {
            plat_close(f);
        }
#else
        plat_close(f);
#endif
        fail(4);
        return;
    }
    file_of_sft[sft] = f;
    file_action[sft] = FILE_NONE;
    file_stamped[sft] = 0;
    wr8(jft(h), sft);
    rt_r.ax = h;
    set_cf(0);
}

#if RT_DOS_EMM_DEVICE && !RT_DOS_EMM_INFO
/* The reference's EMS driver device (its EMS check: open, AX=4407h, close). */
static int is_emm(const char *path)
{
    static const char name[] = "EMMXXXX0";
    for (int k = 0; k < (int)sizeof name; ++k) {
        if (path[k] != name[k]) {
            return 0;
        }
    }
    return 1;
}
#endif

/* AH=3Dh: AL access 0 read, 1 write, 2 read/write (sharing bits ignored). */
static void open_file(uint16_t cs, uint16_t ip)
{
    char path[80];
    path_of(lin(G_DS, rt_r.dx), path, sizeof path);
    uint8_t access = AL(rt_r.ax) & 7;
    if (access > 2) {
        rt_unsupported("file access mode", 0x21, cs, ip);
    }
#if RT_DOS_EMM_DEVICE && !RT_DOS_EMM_INFO
    if (is_emm(path)) {
        install(EMM_DEVICE);
        return;
    }
#elif RT_DOS_EMM_DEVICE
    const char *base = path;
    for (const char *c = path; *c; ++c) {
        if (*c == '/') {
            base = c + 1;
        }
    }
    int device = 1;     /* DOS finds a device by its name in any directory */
    for (int k = 0; k < 9 && device; ++k) {     /* the NUL included; stops at a mismatch */
        device = base[k] == "EMMXXXX0"[k];
    }
    if (device) {
        install(EMM_DEVICE);
        return;
    }
#endif
    int32_t f = plat_open(path, access);
    if (f < 0) {
        fail(2);
        return;
    }
    install(f);
}

/* AH=3Ch: CX attributes (the reference stores files as archive). */
static void create_file(void)
{
    char path[80];
    path_of(lin(G_DS, rt_r.dx), path, sizeof path);
    int32_t f = plat_create(path);
    if (f < 0) {
        fail(5);
        return;
    }
    next_search = 0;  /* DOS create empties the cache but retains live searches. */
    install(f);
}

/* AH=41h: AX unchanged on success. */
static void delete_file(void)
{
    char path[80];
    path_of(lin(G_DS, rt_r.dx), path, sizeof path);
    if (plat_delete(path) < 0) {
        fail(2);
        return;
    }
    set_cf(0);
}

#if RT_DOS_WRITE_STRING
/* AH=09h: the string at DS:DX up to its '$' to the console, as handle 1 shows it;
 * AL = '$' (DOSBox-X dos.cpp). */
static void write_string(void)
{
    uint8_t c, chunk[64];
    uint32_t n = 0;
    for (uint16_t k = 0; (c = rd8(lin(G_DS, (uint16_t)(rt_r.dx + k)))) != '$'; ++k) {
        chunk[n++] = c;
        if (n == sizeof chunk) {
            plat_console(chunk, n);
            n = 0;
        }
        if (k == 0xffff) {
            rt_stop("AH=09h string without '$'", G_DS, rt_r.dx);
        }
    }
    if (n) {
        plat_console(chunk, n);
    }
    rt_r.ax = (uint16_t)((rt_r.ax & 0xff00) | '$');
}
#endif

/* AH=40h to a file handle (CX=0 truncates at the position) or to CON, the
 * exits' text, every byte answered as written. */
static void write_file(uint16_t cs, uint16_t ip)
{
    int con = rt_r.bx < HANDLES && rd8(jft(rt_r.bx)) == CON_SFT;
    if (!con && rt_r.bx < 5) {
        rt_unsupported("write to a device handle", 0x21, cs, ip);
    }
    int32_t f = con ? 0 : file_of(rt_r.bx);
    if (f < 0) {
        fail(6);
        return;
    }
    uint32_t a = lin(G_DS, rt_r.dx);
    if (a + rt_r.cx > RT_GUEST_BYTES) {
        rt_stop("write past guest memory", a, rt_r.cx);
    }
    uint8_t *span = rt_span(a, rt_r.cx);
    rt_span_order(span, rt_r.cx);
    int32_t put = rt_r.cx;
    if (con) {
        plat_console(span, rt_r.cx);
    } else {
        put = plat_write(f, span, rt_r.cx);
    }
    rt_span_order(span, rt_r.cx);
    if (put < 0) {
        fail(5);
        return;
    }
    if (!con) {
        file_action[rd8(jft(rt_r.bx))] = FILE_WRITE;
    }
    rt_r.ax = (uint16_t)put;
    set_cf(0);
}

static void close_file(void)
{
#if RT_DOS_EMM_DEVICE
    if (emm_device(rt_r.bx)) {
        file_of_sft[rd8(jft(rt_r.bx))] = -1;
        wr8(jft(rt_r.bx), 0xff);
        SET_AL(rt_r.ax, 1);
        set_cf(0);
        return;
    }
#endif
#if RT_DOS_DEVICE_REFS
    if (rt_r.bx < HANDLES && rd8(jft(rt_r.bx)) < FIRST_FILE_SFT) {
        uint8_t sft = rd8(jft(rt_r.bx));
        if (device_refs[sft] == 0) {
            rt_stop("device close below its reference count", sft, rt_r.bx);
        }
        SET_AL(rt_r.ax, device_refs[sft]--);    /* the count before the close */
        wr8(jft(rt_r.bx), 0xff);
        set_cf(0);
        return;
    }
#endif
    int32_t f = file_of(rt_r.bx);
    if (f < 0) {
        fail(6);
        return;
    }
    uint8_t sft = rd8(jft(rt_r.bx));
    if (file_action[sft] == FILE_WRITE) stamp_file(sft);
    if (file_stamped[sft]) plat_file_stamp(f, file_time[sft], file_date[sft]);
    file_of_sft[sft] = -1;
    wr8(jft(rt_r.bx), 0xff);
    plat_close(f);
    SET_AL(rt_r.ax, 1);         /* reference: AL = reference count before close */
    set_cf(0);
}

#if RT_DOS_READ_WORDS
/* n bytes from s stored reversed below end: four at a time with a byte swap, then the tail
 * bytes. */
static void reversed(uint8_t *end, const uint8_t *s, uint32_t n)
{
    for (; n >= 4; n -= 4, s += 4) {
        end -= 4;
        *(rt_u32 *)end = __builtin_bswap32(*(const rt_u32 *)s);
    }
    while (n--) {
        *--end = *s++;
    }
}
#endif

static void read_file(void)
{
    int32_t f = file_of(rt_r.bx);
    if (f < 0) {
        fail(6);
        return;
    }
    uint32_t a = lin(G_DS, rt_r.dx);
    if (a + rt_r.cx > RT_GUEST_BYTES) {
        rt_stop("read past guest memory", a, rt_r.cx);
    }
    uint8_t sft = rd8(jft(rt_r.bx));
    if (file_action[sft] == FILE_WRITE) stamp_file(sft);
    file_action[sft] = FILE_READ;
    /* Through a buffer: a short read (end of file) must leave the rest of the
     * reversed span untouched. */
#if RT_DOS_READ_WORDS || RT_STATICS_ALIGNED
    static uint8_t buf[0x1000] __attribute__((aligned(4)));
#else
    static uint8_t buf[0x1000];
#endif
    uint32_t got = 0, want;
    int32_t n;
    do {
        want = rt_r.cx - got < sizeof buf ? rt_r.cx - got : sizeof buf;
        n = plat_read(f, buf, want);
        if (n < 0) {
            fail(5);
            return;
        }
        RT_FILE_READ_HOOK(buf, (uint32_t)n);
#if RT_DOS_READ_WORDS
        reversed(rt_span_w(a + got, (uint32_t)n) + n, buf, (uint32_t)n);
#else
        uint8_t *d = rt_span(a + got, 1);
        rt_wrote(a + got, (uint32_t)n);
        for (int32_t k = 0; k < n; ++k) {
            *d-- = buf[k];
        }
#endif
        got += (uint32_t)n;
    } while ((uint32_t)n == want && got < rt_r.cx);
    rt_r.ax = (uint16_t)got;
    set_cf(0);
}

static void seek_file(void)
{
    int32_t f = file_of(rt_r.bx);
    if (f < 0) {
        fail(6);
        return;
    }
    int32_t pos = plat_seek(f, (int32_t)((uint32_t)rt_r.cx << 16 | rt_r.dx), AL(rt_r.ax));
    if (pos < 0) {
        fail(0x19);
        return;
    }
    file_action[rd8(jft(rt_r.bx))] = FILE_NONE;
    rt_r.ax = (uint16_t)pos;
    rt_r.dx = (uint16_t)((uint32_t)pos >> 16);
    set_cf(0);
}

static void ioctl(uint16_t cs, uint16_t ip)
{
#if RT_DOS_STATUS_FILES
    if (AL(rt_r.ax) == 7) {     /* output status: a file or EMMXXXX0 is always ready */
#if RT_DOS_EMM_DEVICE
        if (!emm_device(rt_r.bx) && file_of(rt_r.bx) < 0) {
#else
        if (file_of(rt_r.bx) < 0) {
#endif
            fail(6);
            return;
        }
        SET_AL(rt_r.ax, 0xff);
        set_cf(0);
        return;
    }
#endif
#if RT_DOS_EMM_DEVICE && RT_DOS_EMM_INFO
    if (emm_device(rt_r.bx) && AL(rt_r.ax) <= 7 && AL(rt_r.ax) != 0 && AL(rt_r.ax) != 7) {
        rt_unsupported("IOCTL subfunction on EMMXXXX0", 0x21, cs, ip);
    }
    if (emm_device(rt_r.bx) && AL(rt_r.ax) == 7) {
        SET_AL(rt_r.ax, 0xff);      /* reference: output ready */
        set_cf(0);
        return;
    }
#endif
    if (AL(rt_r.ax) != 0) {
        rt_unsupported("IOCTL subfunction", 0x21, cs, ip);
    }
#if RT_DOS_EMM_DEVICE && RT_DOS_EMM_INFO
    if (emm_device(rt_r.bx)) {
        rt_r.ax = rt_r.dx = 0xc080; /* reference: character device, IOCTL supported */
    } else
#endif
    if (rt_r.bx < 5) {
        rt_r.ax = rt_r.dx = 0x80d3;   /* reference: character device, CON */
    } else if (file_of(rt_r.bx) >= 0) {
        rt_r.ax = rt_r.dx = 0x0002;   /* drive C:, not written */
    } else {
        fail(6);
        return;
    }
    set_cf(0);
}

static void attributes(uint16_t cs, uint16_t ip)
{
    char path[80];
    if (AL(rt_r.ax) != 0) {
        rt_unsupported("set file attributes", 0x21, cs, ip);
    }
    path_of(lin(G_DS, rt_r.dx), path, sizeof path);
    int32_t f = plat_open(path, 0);
    if (f < 0) {
        fail(2);
        return;
    }
    plat_close(f);
    rt_r.ax = rt_r.cx = 0x0020;  /* reference: archive */
    set_cf(0);
}

static uint32_t mcb_at(uint16_t seg)
{
    uint32_t m = lin(seg, 0);
    if (rd8(m) != 'M' && rd8(m) != 'Z') {
        rt_stop("corrupt MCB chain", seg, rd8(m));
    }
    return m;
}

/* AH=48h: DOS first fit (the reference strategy 0) after merging adjacent
 * free blocks: a free block of the exact size is taken whole, a larger one
 * split with the new block named after the program. */
static void allocate(void)
{
    for (uint16_t seg = RT_ENV_SEG - 1; rd8(mcb_at(seg)) == 'M'; ) {
        uint32_t m = lin(seg, 0), next = mcb_at(seg + rd16(m + 3) + 1);
        if (rd16(m + 1) == 0 && rd16(next + 1) == 0) {
            wr8(m, rd8(next));
            wr16(m + 3, rd16(m + 3) + rd16(next + 3) + 1);
        } else {
            seg += rd16(m + 3) + 1;
        }
    }
    uint16_t want = rt_r.bx, biggest = 0;
    uint32_t name = lin(rt_psp() - 1, 8);
    for (uint16_t seg = RT_ENV_SEG - 1;; ) {
        uint32_t m = mcb_at(seg);
        uint8_t type = rd8(m);
        uint16_t size = rd16(m + 3);
        if (rd16(m + 1) == 0 && size == want) {
            wr16(m + 1, rt_psp());
            rt_r.ax = seg + 1;
            set_cf(0);
            return;
        }
        if (rd16(m + 1) == 0 && size > want) {
            uint32_t rest = lin(seg + want + 1, 0);
            wr8(rest, type);
            wr16(rest + 1, 0);
            wr16(rest + 3, size - want - 1);
            wr8(m, 'M');
            wr16(m + 1, rt_psp());
            wr16(m + 3, want);
            for (int k = 0, end = 0; k < 8; ++k) {
                uint8_t c = end ? 0 : rd8(name + k);
                end |= c == 0;
                wr8(m + 8 + k, c);
            }
            rt_r.ax = seg + 1;
            set_cf(0);
            return;
        }
        if (rd16(m + 1) == 0 && size > biggest) {
            biggest = size;
        }
        if (type == 'Z') {
            rt_r.bx = biggest;
            fail(8);
            return;
        }
        seg += size + 1;
    }
}

#if RT_DOS_FREE_MEM && RT_DOS_FREE_OWNED
/* AH=49h: the block at ES is free (its MCB owner 0). No MCB below ES is error 9,
 * as DOSBox-X's DOS_FreeMemory; a block the program does not own stops (the MCB
 * is read at ES - 1 wherever ES lies). */
static void release(uint16_t cs, uint16_t ip)
{
    uint32_t m = lin(G_ES - 1, 0);
    if (rd8(m) != 'M' && rd8(m) != 'Z') {
        fail(9);
        return;
    }
    if (rd16(m + 1) != rt_psp()) {
        rt_unsupported("free of a block the program does not own", 0x21, cs, ip);
    }
    wr16(m + 1, 0);
    set_cf(0);
}
#elif RT_DOS_FREE_MEM
/* AH=49h: the block at ES freed (DOSBox-X DOS_FreeMemory: its owner cleared, no merge;
 * AH=48h merges free neighbours); error 9 for a segment below the first MCB or without
 * a valid MCB below it. */
static void free_memory(void)
{
    uint16_t seg = G_ES;
    uint8_t type = seg > RT_ENV_SEG - 1 ? rd8(lin(seg - 1, 0)) : 0;
    if (type != 'M' && type != 'Z') {
        fail(9);
        return;
    }
    wr16(lin(seg - 1, 1), 0);
    set_cf(0);
}
#endif

#if RT_DOS_LOAD_OVERLAY
/* AX=4B03h: load the overlay DS:DX at the segment and relocation factor of the
 * parameter block ES:BX, as DOSBox-X's DOS_Execute: the MZ load image read to
 * segment:0, each relocation word plus the factor; AX = DX = 0. The only overlay
 * is the driver the build translated (the generated program's driver_name, at
 * driver_segment): another file or segment is a stop. */
static void load_overlay(uint16_t cs, uint16_t ip)
{
    char path[80];
    path_of(lin(G_DS, rt_r.dx), path, sizeof path);
    uint32_t block = lin(G_ES, rt_r.bx);
    uint16_t seg = rd16(block), reloc = rd16(block + 2);
    const char *name = path, *want = driver_name;
    for (const char *c = path; *c; ++c) {
        name = *c == '/' ? c + 1 : name;
    }
    int k = 0;
    while (name[k] && name[k] == want[k]) {
        ++k;
    }
    if (name[k] || want[k]) {
        rt_unsupported("overlay load of another file than the translated driver", 0x21, cs, ip);
    }
    if (seg != driver_segment || reloc != driver_segment) {
        rt_stop("the driver loaded at another segment than driver_segment (seg, reloc)", seg, reloc);
    }
    int32_t f = plat_open(path, 0);
    if (f < 0) {
        fail(2);
        return;
    }
    uint8_t h[0x1c];
    if (plat_read(f, h, sizeof h) != sizeof h) {
        rt_stop("driver: short header", 0, 0);
    }
#define HW(o) ((uint16_t)(h[o] | h[(o) + 1] << 8))
    if (HW(0) != 0x5a4d) {
        rt_stop("driver: not MZ", HW(0), 0);
    }
    uint32_t size = HW(4) * 512u - (HW(2) ? 512u - HW(2) : 0) - HW(8) * 16u;
    plat_seek(f, HW(8) * 16, 0);
    uint8_t *image = rt_span_w(lin(seg, 0), size);
    if (plat_read(f, image, size) != (int32_t)size) {
        rt_stop("driver: short read", size, 0);
    }
    rt_span_order(image, size);
    plat_seek(f, HW(0x18), 0);
    for (uint16_t n = 0; n < HW(6); ++n) {
        uint8_t r[4];
        if (plat_read(f, r, 4) != 4) {
            rt_stop("driver: short relocation", n, 0);
        }
        uint32_t a = lin(seg + (r[2] | r[3] << 8), r[0] | r[1] << 8);
        wr16(a, rd16(a) + reloc);
    }
#undef HW
    plat_close(f);
    rt_r.ax = 0;
    rt_r.dx = 0;
    set_cf(0);
}
#endif

#if RT_DOS_GET_DATE
/* AH=2Ah: the cached calendar, AL the day of the week (0 Sunday). */
static void get_date(void)
{
    uint32_t y = dos_calendar >> 16, m = (dos_calendar >> 8) & 255, d = dos_calendar & 255;
    static const uint8_t offsets[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    uint32_t yy = m < 3 ? y - 1 : y;
    SET_AL(rt_r.ax, (yy + yy / 4 - yy / 100 + yy / 400 + offsets[m - 1] + d) % 7);
    rt_r.cx = (uint16_t)y;
    rt_r.dx = (uint16_t)(m << 8 | d);
}
#endif

#if RT_DOS_GET_DIR && !RT_DOS_CURRENT_DIR
/* AH=47h: the current directory of drive DL (0 default, 3 C:) at DS:SI, the
 * game directory's name; AX = 0100h as the reference. */
static void get_directory(uint16_t cs, uint16_t ip)
{
    uint8_t drive = (uint8_t)rt_r.dx;
    if (drive != 0 && drive != 3) {
        rt_unsupported("current directory of another drive than C:", 0x21, cs, ip);
    }
    static const char dir[] = RT_PORT_DIR;
    uint32_t a = lin(G_DS, rt_r.si);
    for (uint32_t k = 0; k < sizeof dir; ++k) {
        wr8(a + k, (uint8_t)dir[k]);
    }
    rt_r.ax = 0x0100;
    set_cf(0);
}
#endif

#if RT_DOS_GAME_DIR && !RT_DOS_CURRENT_DIR
/* AH=3Bh: only to the current directory, C:\RT_PORT_DIR (the platform's file root
 * is fixed there). Reference: AX=0000, CF clear. */
static void change_dir(uint16_t cs, uint16_t ip)
{
    static const char dir[] = "\\" RT_PORT_DIR;
    uint32_t a = lin(G_DS, rt_r.dx);
    if (rd8(a + 1) == ':') {
        if ((rd8(a) | 0x20) != 'c') {
            rt_unsupported("directory change to another drive than C:", 0x21, cs, ip);
        }
        a += 2;
    }
    for (int k = 0; dir[k]; ++k, ++a) {
        uint8_t c = rd8(a);
        if ((c == '/' ? '\\' : c >= 'a' && c <= 'z' ? c - 32 : c) != (uint8_t)dir[k]) {
            rt_unsupported("directory change other than to C:\\" RT_PORT_DIR, 0x21, cs, ip);
        }
    }
    if (rd8(a) == '\\' || rd8(a) == '/') {
        ++a;
    }
    if (rd8(a)) {
        rt_unsupported("directory change other than to C:\\" RT_PORT_DIR, 0x21, cs, ip);
    }
    rt_r.ax = 0;
    set_cf(0);
}
#endif

/* AH=4Ah: DOS 5 shrink/grow of the PSP's block with the next MCB. */
static void resize(uint16_t cs, uint16_t ip)
{
#if RT_DOS_RESIZE_JOIN
    /* The block at ES with the free last block after it, if any (a shrink
     * made it), as one: the size it can take; it must end the chain. */
    uint16_t seg = G_ES;
    uint32_t m = lin(seg - 1, 0);
    uint16_t size = rd16(m + 3);
    uint32_t avail = size;
    uint8_t type = rd8(m);
    uint32_t after = lin(seg + size, 0);
    if (type == 'M' && rd8(after) == 'Z' && rd16(after + 1) == 0) {
        avail += 1u + rd16(after + 3);
        type = 'Z';
    }
    if (type != 'Z' || rt_r.bx > avail) {
        rt_unsupported("resize other than of the last block within memory", 0x21, cs, ip);
    }
    if (rt_r.bx < avail) {
        uint32_t next = lin(seg + rt_r.bx, 0);
        wr8(next, 'Z');
        wr16(next + 1, 0);
        wr16(next + 3, (uint16_t)(avail - rt_r.bx - 1));
        wr8(m, 'M');
    } else {
        wr8(m, 'Z');
    }
    wr16(m + 3, rt_r.bx);   /* the PSP's memory top stays (DOSBox-X DOS_ResizeMemory) */
#else
    /* only a shrink of the last block; the PSP's memory top follows it */
    uint16_t seg = G_ES;
    uint32_t m = lin(seg - 1, 0);
    uint16_t total = rd16(m + 3);
    if (rd8(m) != 'Z' || rt_r.bx > total) {
        rt_unsupported("resize other than shrinking the last block", 0x21, cs, ip);
    }
    if (rt_r.bx < total) {
        uint32_t next = lin(seg + rt_r.bx, 0);
        wr8(next, 'Z');
        wr16(next + 1, 0);
        wr16(next + 3, total - rt_r.bx - 1);
        wr8(m, 'M');
        wr16(m + 3, rt_r.bx);
        if (seg == rt_psp()) {
            wr16(lin(seg, 2), seg + rt_r.bx);
        }
    }
#endif
    rt_r.ax = seg;
    set_cf(0);
}

/* AH=2Ch: DOS time from the BIOS tick count (reference: no RTC read after
 * start-up), hundredths = ticks * 100 * 65536 / 1193182, exact. */
static uint32_t dos_centiseconds(void)
{
    uint8_t days = rd8(0x470);
    wr8(0x470, 0);
    while (days--) {
        uint32_t year = dos_calendar >> 16, month = (dos_calendar >> 8) & 255;
        uint32_t day = (dos_calendar & 255) + 1;
        static const uint8_t lengths[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
        uint32_t length = lengths[month - 1] + (month == 2 && year % 4 == 0 &&
                                               (year % 100 != 0 || year % 400 == 0));
        if (day > length) { day = 1; if (++month > 12) { month = 1; ++year; } }
        dos_calendar = year << 16 | month << 8 | day;
    }
    uint32_t ticks = rd32(0x46c);
    uint32_t a = ticks * 100, q = a / 1193182, r = a % 1193182;
    uint32_t t = q * 65536;
    r *= 256;
    t += (r / 1193182) * 256;
    r = (r % 1193182) * 256;
    t += r / 1193182;
    return t;
}

static void get_time(void)
{
    uint8_t midnight = rd8(0x470);
    uint32_t t = dos_centiseconds();
    rt_r.dx = (uint16_t)((t / 100 % 60) << 8 | t % 100);
    t /= 6000;
    rt_r.cx = (uint16_t)((t / 60 % 24) << 8 | t % 60);
    SET_AL(rt_r.ax, midnight);
}

/* AH=07h (RT_DOS_RAW_INPUT)/08h: CON input, no echo (07h without the break check: the
 * reference's DOS reads both alike), as the reference's CON device reads INT 16h
 * AH=10h: an F0h low byte reads as 0; a 0 or E0h low byte gives 0, then the
 * scan code. */
/* A port with a resume record (RT_RESUME_TAG) keeps it at file scope in all its builds
 * (rt_dos_fields saves it), so they share one layout. */
#ifdef RT_RESUME_TAG
static uint8_t scan_next;   /* read_char: the scan code a 0 character announced */
#endif
static void read_char(uint16_t cs, uint16_t ip)
{
#ifndef RT_RESUME_TAG
    static uint8_t scan_next;
#endif
    if (scan_next) {
        SET_AL(rt_r.ax, scan_next);
        scan_next = 0;
        return;
    }
#if RT_KEY_READS
    rt_key_wait("console read with no key buffered", 0x21, cs, ip);
#else
    if (!rt_key_available()) {
        rt_unsupported("console read with no key buffered", 0x21, cs, ip);
    }
#endif
    uint16_t key = rt_key_take();
    uint8_t c = (uint8_t)key, scan = (uint8_t)(key >> 8);
    if (scan && (c == 0xf0 || c == 0xe0)) {
        c = 0;
    }
    SET_AL(rt_r.ax, c);
    if (!c) {
        scan_next = scan;
    }
}

/* DTA as the reference's DOSBox-X lays it out (DOS_DTA): search state, then
 * the found entry. */
#define DTA_DRIVE 0x00
#define DTA_SPNAME 0x01     /* the pattern's name part as written, 8 bytes */
#define DTA_SPEXT 0x09      /* its extension, 3 bytes */
#define DTA_SATTR 0x0c
#define DTA_SEARCH 0x0d     /* DOSBox directory-search slot */
#define DTA_ATTR 0x15
#define DTA_TIME 0x16
#define DTA_DATE 0x18
#define DTA_SIZE 0x1a
#define DTA_NAME 0x1e

/* "NAME.EXT" (or a pattern field pair) -> 11-char FCB form, '*' as '?' fill */
static int fcb_form(const char *name, int n, const char *ext, int e, char out[11])
{
    for (int k = 0, j = 0; k < 8; ++k) {
        char c = j < n ? name[j] : ' ';
        if (c == '*') {
            c = '?';
        } else {
            ++j;
        }
        out[k] = c;
    }
    for (int k = 0, j = 0; k < 3; ++k) {
        char c = j < e ? ext[j] : ' ';
        if (c == '*') {
            c = '?';
        } else {
            ++j;
        }
        out[8 + k] = c;
    }
    return n <= 8 && e <= 3;
}

static int field_len(uint32_t a, int max)
{
    int n = 0;
    while (n < max && rd8(a + n)) {
        ++n;
    }
    return n;
}

/* Search from the DTA's state: the next platform entry matching its pattern. */
static int find_next_entry(void)
{
    uint32_t dta = lin(dta_seg, dta_off);
    uint16_t slot = rd16(dta + DTA_SEARCH);
    if (slot >= SEARCH_SLOTS || !searches[slot].active) {
        fail(0x12);
        return 0;
    }
    char pat[11], fcb[11], spname[8], spext[3], name[16];
    for (int k = 0; k < 8; ++k) {
        spname[k] = (char)rd8(dta + DTA_SPNAME + k);
    }
    for (int k = 0; k < 3; ++k) {
        spext[k] = (char)rd8(dta + DTA_SPEXT + k);
    }
    fcb_form(spname, field_len(dta + DTA_SPNAME, 8), spext, field_len(dta + DTA_SPEXT, 3), pat);
    struct plat_file_info info;
#if RT_DOS_DIR_ENTRIES
    int kind;
    while ((kind = search_next(slot, name)) != 0) {
        int dir = kind == 2;
        if (dir && !(rd8(dta + DTA_SATTR) & 0x10)) {
            continue;  /* DOSBox: a directory only for a search with attribute 10h */
        }
#else
    while (search_next(slot, name)) {
#endif
        int n = 0;
        for (; name[n]; ++n) {
            name[n] = name[n] >= 'a' && name[n] <= 'z' ? (char)(name[n] - 32) : name[n];
        }
        const char *dot = 0;
        for (int k = 0; k < n; ++k) {
            dot = name[k] == '.' ? name + k : dot;
        }
        int base = dot ? (int)(dot - name) : n, ext = dot ? n - base - 1 : 0;
#if RT_DOS_DIR_ENTRIES
        if (name[0] == '.') {
            base = n, ext = 0, dot = 0;  /* "." and "..": a name without extension */
        }
#endif
        if (!fcb_form(name, base, dot ? dot + 1 : "", ext, fcb)) {
            continue;  /* not an 8.3 name: DOS cannot see it */
        }
        int match = 1;
        for (int k = 0; k < 11; ++k) {
            match &= pat[k] == '?' || pat[k] == fcb[k];
        }
        if (!match) {
            continue;
        }
        char path[sizeof searches[slot].directory + 14];
        int at = 0;
        for (const char *d = searches[slot].directory; *d; ++d) path[at++] = *d;
        if (at) path[at++] = '/';
        for (int k = 0; k <= n; ++k) path[at + k] = name[k];
#if RT_DOS_DIR_ENTRIES
        if (name[0] == '.') {
            /* "." is the searched directory; ".." the game directory's parent is
             * outside the game's files: the game directory stands for it */
            at = 0;
            for (const char *d = searches[slot].directory; *d; ++d) path[at++] = *d;
            path[at] = 0;
        }
        if (plat_file_info(path, &info) != dir) {
            continue;  /* gone since the snapshot, or no longer of its kind */
        }
        wr8(dta + DTA_ATTR, dir ? 0x10 : 0x20);  /* DOSBox: a directory, else archive (AH=43h) */
#else
        if (plat_file_info(path, &info) < 0) {
            continue;  /* gone since the snapshot */
        }
#endif
#if RT_DOS_DIR_ENTRIES
#elif RT_DOS_FIND_DIRS
        if (info.attr == 0x10 && !(rd8(dta + DTA_SATTR) & 0x10)) {
            continue;  /* a directory: only for a search that asks for them */
        }
        wr8(dta + DTA_ATTR, info.attr);  /* files archive, as AH=43h */
#else
        wr8(dta + DTA_ATTR, 0x20);  /* archive, as AH=43h */
#endif
        wr16(dta + DTA_TIME, info.dos_time);
        wr16(dta + DTA_DATE, info.dos_date);
        wr32(dta + DTA_SIZE, info.size);
        for (int k = 0; k <= n; ++k) {
            wr8(dta + DTA_NAME + k, (uint8_t)name[k]);
        }
        rt_r.ax = 0;  /* reference: undocumented AX=0 */
        set_cf(0);
        return 1;
    }
    searches[slot].active = 0;
    fail(0x12);  /* no more files */
    return 0;
}

/* AH=4Eh: the reference's SetupSearch (raw pattern fields), then the search. */
static void find_first(uint16_t cs, uint16_t ip)
{
    char path[80];
    path_of(lin(G_DS, rt_r.dx), path, sizeof path);
    if (AL(rt_r.cx) & 0x08) {
        rt_unsupported("find first of a volume label", 0x21, cs, ip);
    }
#if RT_DOS_FIND_DIRS
    for (const char *c = path; *c; ++c) {   /* the "." and ".." entries are not modelled */
        if ((AL(rt_r.cx) & 0x10) && (*c == '?' || *c == '*')) {
            rt_unsupported("directory search with a wildcard", 0x21, cs, ip);
        }
    }
#endif
    uint16_t checked = 0;
    while (checked < SEARCH_SLOTS && searches[next_search].active) {
        next_search = (next_search + 1) % SEARCH_SLOTS;
        ++checked;
    }
    if (checked == SEARCH_SLOTS) {
        rt_dos_close();
        next_search = 0;
    }
    uint16_t slot = next_search;
    next_search = (next_search + 1) % SEARCH_SLOTS;
    searches[slot].active = 1;
    searches[slot].remaining = 0;
    char *find_dir = searches[slot].directory;
    int slash = -1;
    for (int k = 0; path[k]; ++k) {
        slash = path[k] == '/' ? k : slash;
    }
    for (int k = 0; k < slash; ++k) {
        find_dir[k] = path[k];
    }
    find_dir[slash < 0 ? 0 : slash] = 0;
    search_snapshot(slot);
    const char *pattern = path + slash + 1;
    uint32_t dta = lin(dta_seg, dta_off);
    for (int k = 0; k < 11; ++k) {
        wr8(dta + DTA_SPNAME + k, 0);
    }
    wr8(dta + DTA_DRIVE, 2);  /* C: */
    wr8(dta + DTA_SATTR, AL(rt_r.cx));
    int n = 0;
    while (pattern[n] && pattern[n] != '.') {
        ++n;
    }
    for (int k = 0; k < n && k < 8; ++k) {
        wr8(dta + DTA_SPNAME + k, (uint8_t)pattern[k]);
    }
    for (int k = 0; pattern[n] && pattern[n + 1 + k] && k < 3; ++k) {
        wr8(dta + DTA_SPEXT + k, (uint8_t)pattern[n + 1 + k]);
    }
    wr16(dta + DTA_SEARCH, slot);
    find_next_entry();
}

#if RT_DOS_BREAK_FLAG
static uint8_t break_check;  /* DOS BREAK, off at boot (DOSBox-X: AX=3301h DL=0) */
#endif

void rt_int21(uint16_t cs, uint16_t ip)
{
    uint8_t ah = AH(rt_r.ax);
    /* DOS saves the caller's SS:SP (after the frame and 9 pushed words) */
    if (ah != 0x50 && ah != 0x51 && ah != 0x62 && ah != 0x64 && ah < 0x6c) {
        uint32_t p = lin(rt_psp(), 0);
        wr16(p + 0x2e, (uint16_t)(rt_r.sp - 6 - 18));
        wr16(p + 0x30, G_SS);
    }
    switch (ah) {
    case 0x0d: break;  /* DOSBox disk reset preserves registers and search slots. */
#if RT_DOS_SELECT_DRIVE
    case 0x0e:  /* select drive: only C:, the current one; reference: 26 logical drives */
        if (AL(rt_r.dx) != 2) {
            rt_unsupported("select of a drive other than C:", 0x21, cs, ip);
        }
        SET_AL(rt_r.ax, 0x1a);
        break;
#endif
#if RT_DOS_GET_DRIVE && !RT_DOS_DRIVE_SDA
    case 0x19: SET_AL(rt_r.ax, 2); break;  /* current drive C: */
#endif
#if RT_DOS_GET_DATE
    case 0x2a: get_date(); break;
#endif
#if RT_DOS_GAME_DIR && !RT_DOS_CURRENT_DIR
    case 0x3b: change_dir(cs, ip); break;
#endif
#if RT_DOS_GET_DIR && !RT_DOS_CURRENT_DIR
    case 0x47: get_directory(cs, ip); break;
#endif
#if RT_DOS_FREE_MEM && RT_DOS_FREE_OWNED
    case 0x49: release(cs, ip); break;
#endif
#if RT_DOS_LOAD_OVERLAY
    case 0x4b:
        if (AL(rt_r.ax) != 3) {
            rt_unsupported("EXEC other than an overlay load", 0x21, cs, ip);
        }
        load_overlay(cs, ip);
        break;
#endif
#if RT_DOS_RAW_INPUT
    case 0x07:
#endif
    case 0x08: read_char(cs, ip); break;
    case 0x0b:  /* CON input status */
#if RT_KEY_IDLE
        ++rt_key_polls;
#endif
        SET_AL(rt_r.ax, rt_key_available() ? 0xff : 0x00);
        break;
    case 0x1a:
        set_dta(G_DS, rt_r.dx);
        break;
#if RT_DOS_GET_DTA
    case 0x2f:  /* current DTA in ES:BX, nothing else changed */
        rt_r.bx = dta_off;
        G_ES = dta_seg;
        break;
#endif
    case 0x1b:  /* reference: allocation info of drive C: */
        SET_AL(rt_r.ax, RT_DRIVE_CLUSTER_SECTORS);
        rt_r.cx = RT_DRIVE_SECTOR_BYTES;
        rt_r.dx = RT_DRIVE_CLUSTERS;
        rt_r.bx = RT_MEDIA_OFF;
        G_DS = RT_MEDIA_SEG;
        break;
    case 0x25:
        wr16(AL(rt_r.ax) * 4, rt_r.dx);
        wr16(AL(rt_r.ax) * 4 + 2, G_DS);
        break;
    case 0x2c: get_time(); break;
    case 0x30:
        if (AL(rt_r.ax) == 0) {
            SET_AH(rt_r.bx, 0xff);
        }
        rt_r.ax = 0x0005;
        SET_AL(rt_r.bx, 0);
        rt_r.cx = 0;
        break;
#if RT_DOS_BREAK_FLAG
    case 0x33:  /* Ctrl-Break checking: get (AL=0) or set (AL=1) the flag in DL */
        if (AL(rt_r.ax) == 0x00)
            rt_r.dx = (uint16_t)((rt_r.dx & 0xff00) | break_check);
        else if (AL(rt_r.ax) == 0x01)
            break_check = (uint8_t)(rt_r.dx & 1);
        else
            rt_unsupported("DOS function", 0x21, cs, ip);
        break;
#endif
#if RT_DOS_WRITE_STRING
    case 0x09: write_string(); break;
#endif
#if RT_DOS_GET_DRIVE && RT_DOS_DRIVE_SDA
    case 0x19: SET_AL(rt_r.ax, rd8(DOS_SDA + 0x16)); break;    /* the current drive */
#endif
    case 0x35:
        rt_r.bx = rd16(AL(rt_r.ax) * 4);
        G_ES = rd16(AL(rt_r.ax) * 4 + 2);
        break;
#if RT_DOS_DISK_FREE
    case 0x36: disk_free(); break;
#endif
#if RT_DOS_MAKE_DIR
    case 0x39: make_dir(); break;
#endif
#if RT_DOS_GAME_DIR && RT_DOS_CURRENT_DIR
    case 0x3b: change_dir(); break;
#endif
#if RT_DOS_GET_DIR && RT_DOS_CURRENT_DIR
    case 0x47: get_dir(); break;
#endif
    case 0x3c: create_file(); break;
    case 0x3d: open_file(cs, ip); break;
    case 0x3e: close_file(); break;
    case 0x3f: read_file(); break;
    case 0x40: write_file(cs, ip); break;
    case 0x41: delete_file(); break;
    case 0x42: seek_file(); break;
    case 0x43: attributes(cs, ip); break;
    case 0x44: ioctl(cs, ip); break;
    case 0x48: allocate(); break;
#if RT_DOS_FREE_MEM && !RT_DOS_FREE_OWNED
    case 0x49: free_memory(); break;
#endif
    case 0x4a: resize(cs, ip); break;
    case 0x4e: find_first(cs, ip); break;
    case 0x4f: find_next_entry(); break;
    case 0x4c:
        rt_log_hex(RT_PORT_TAG "_EXIT", AL(rt_r.ax));
        plat_exit(AL(rt_r.ax));
    default:
        rt_unsupported("DOS function", 0x21, cs, ip);
    }
}

#ifdef RT_RESUME
/* The module's state for a resume (runtime.h rt_field_fn, snapshot.c): none while a
 * directory search is open. */
int rt_dos_fields(rt_field_fn *f, void *ctx, int saving)
{
    for (int k = 0; saving && k < SEARCH_SLOTS; ++k) {
        if (searches[k].active) {
            return RT_UNSAVED_SEARCH;
        }
    }
    f(ctx, "dos.file_of_sft", file_of_sft, sizeof file_of_sft);
    f(ctx, "dos.file_action", file_action, sizeof file_action);
    f(ctx, "dos.file_stamped", file_stamped, sizeof file_stamped);
    f(ctx, "dos.file_time", file_time, sizeof file_time);
    f(ctx, "dos.file_date", file_date, sizeof file_date);
    f(ctx, "dos.calendar", &dos_calendar, sizeof dos_calendar);
    f(ctx, "dos.dta_seg", &dta_seg, sizeof dta_seg);
    f(ctx, "dos.dta_off", &dta_off, sizeof dta_off);
    f(ctx, "dos.next_search", &next_search, sizeof next_search);
    f(ctx, "dos.scan_next", &scan_next, sizeof scan_next);
#if RT_DOS_DEVICE_REFS
    f(ctx, "dos.device_refs", device_refs, sizeof device_refs);
#endif
#if RT_DOS_GAME_DIR && RT_DOS_CURRENT_DIR
    f(ctx, "dos.current_dir", current_dir, sizeof current_dir);
#endif
#if RT_DOS_BREAK_FLAG
    f(ctx, "dos.break_check", &break_check, sizeof break_check);
#endif
    return 0;
}
#endif
