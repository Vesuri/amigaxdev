/* INT 67h EMS 4.0 as the reference machine (DOSBox-X) answers it (port.h RT_EMS). */
#include "runtime.h"

#if RT_EMS

#define EMS_FRAME 0xe000
#define EMS_HANDLES 16
#define EMS_PHYS 4

/* Store pages live after the state block (RT_EMS_PAGES): they are the truth.
 * A frame page holds its mapped page's bytes only while it is live: a map
 * writes a live page back and leaves the new one in the store. Two copy-free
 * models:
 * - the frame checked at segment loads (RT_EMS_GUARDS 0): accesses copy a page
 *   in first: the runtime's own accessors report theirs (rt_ems_touch,
 *   runtime.h), and a page ES, DS or SS addresses is copied in at once
 *   (generated accesses are not guarded: rt_ems_segments, the translator's
 *   check at a segment load);
 * - the lazy frame with guards (RT_EMS_GUARDS 1): an ES access, and a DS access
 *   in the code the port lists, to pages in the store goes there directly
 *   (guard(): the translator's guards rt_ems_es and rt_ems_ds); other accesses
 *   copy them in first, which the runtime's own accessors report, or at once
 *   while DS outside listed code, or SS, addresses them (rt_ems_segments,
 *   rt_ems_ds_left). The store is reversed, as guest memory is (store()), and
 *   only its first RT_EMS_STORE_PAGES pages have bytes: mapping any other stops.
 * A page mapped at two frame pages is two copies (writes through one are not
 * seen through the other): correct for a game whose map sites alias a page only
 * until the next map. Handles take store pages as DOSBox-X's MEM_AllocatePages
 * does, so after a release a handle's pages can be split across free runs; a
 * release leaves the frame mapped.
 * The older model (RT_EMS_MAP_COPY) copies a mapped page into the frame at its
 * map and back out to the store at its remap: the frame always holds its pages'
 * bytes, no access needs a check, and the store is not reversed (store()). It has
 * no AH=46h-48h (RT_EMS_SAVE_MAP).
 * The lazy frame with merged aliases (RT_EMS_MERGED_ALIASES, with the guards): a
 * page mapped at two frame pages is one memory, as on DOSBox-X: its live copies
 * equal the store when the second is made and are merged against it at the next
 * map call (reconcile); a byte written differently through two of them stops (a
 * read through one of a byte written through another before that call is not
 * modelled). A map writes a live page back at once (no owed write-back), an EMS
 * call at interrupt level stops (no interrupt hold: the guard caches alone are
 * held over IRQ0's handler, rt_ems_cache_hold), an allocation stops when it
 * meets a page outside the store (page numbers are words: RT_EMS_PAGES may
 * exceed 256), and there is no capture sync (rt_ems_sync). */
#if RT_EMS_PAGES > 256 && !RT_EMS_MERGED_ALIASES
#error "store page numbers are bytes"
#endif
static uint16_t ems_free = RT_EMS_PAGES;
RT_ALIGNED static uint16_t pages[EMS_HANDLES];   /* 0: free; handle 0 is the operating system's */
#if RT_EMS_MERGED_ALIASES
RT_ALIGNED static uint16_t page_of[EMS_HANDLES][RT_EMS_STORE_PAGES];
RT_ALIGNED static uint8_t used[RT_EMS_PAGES];
#else
RT_ALIGNED static uint8_t page_of[EMS_HANDLES][RT_EMS_PAGES], used[RT_EMS_PAGES];
#endif
#if RT_EMS_V4_CALLS
RT_ALIGNED static uint8_t names[EMS_HANDLES][8];   /* AH=53h: each handle's name, DOSBox-X's */
#endif
#if RT_EMS_MAP_COPY
RT_ALIGNED static uint16_t mapped[EMS_PHYS];     /* store page + 1, 0: none */
#else
RT_ALIGNED uint16_t rt_ems_mapped[EMS_PHYS];     /* store page + 1, 0: none */
uint8_t rt_ems_live[EMS_PHYS];        /* the frame page holds the mapped page's bytes */
#if RT_EMS_GUARDS && !RT_EMS_MERGED_ALIASES
/* A live frame page mapped away holds the old slot's bytes until the frame
 * page is copied into (expose) or the slot's bytes are needed elsewhere: its
 * write-back is owed. rt_ems_owed[j]: that slot, live nowhere, its store stale,
 * while frame page j maps another; 0: none. Mapped back at j it is live again
 * without a copy; mapped at another frame page it stays owed there, that page's
 * guards take the C path (rt_ems_fast 1), which settles the write-back first
 * (guard), as does copying it in (expose). A handler that slides the frame's
 * pages and restores them at every tick then copies no page. A capture shows an
 * owed slot from frame page j. */
uint16_t rt_ems_owed[EMS_PHYS];
#define owed rt_ems_owed
#endif
#if RT_EMS_GUARDS
/* rt_entry.s EMS_GUARD's table, per frame page: the store displacement (mapped,
 * not live, no live alias: guard()'s rule), 0 (live or unmapped: the frame), or
 * 1 (a live alias: the C path copies it in). */
int32_t rt_ems_fast[EMS_PHYS];
/* rt_entry.s EMS_GUARD's one-entry caches (ES, DS): the segment (its upper
 * word; 0: empty), the lowest offset (its lower word) and the end of the
 * offsets within the frame page the last displaced access lay in, and the base
 * register's value for them. Emptied by every refresh. */
uint32_t rt_ems_cache_es[3], rt_ems_cache_ds[3];

/* Separate and not inlined: a port's sabotage returns at once. */
void __attribute__((noinline)) rt_ems_cache_clear(void)
{
    rt_ems_cache_es[0] = 0;
    rt_ems_cache_ds[0] = 0;
}
#endif
#if RT_EMS_MERGED_ALIASES
/* IRQ0's handler may fill the caches between an interrupted guard's reads of
 * them (production delivers it at any instruction); it maps no EMS page
 * (rt_int67 stops), so the caches it found are still right when it leaves, and
 * are put back. Separate and not inlined: a port's sabotage returns at once
 * from the restore. */
static uint32_t cache_held[6];

void rt_ems_cache_hold(void)
{
    for (int i = 0; i < 3; ++i) {
        cache_held[i] = rt_ems_cache_es[i];
        cache_held[3 + i] = rt_ems_cache_ds[i];
    }
}

void __attribute__((noinline)) rt_ems_cache_restore(void)
{
    for (int i = 0; i < 3; ++i) {
        rt_ems_cache_es[i] = cache_held[i];
        rt_ems_cache_ds[i] = cache_held[3 + i];
    }
}
#endif
#define mapped rt_ems_mapped
#define live rt_ems_live
#if RT_EMS_SAVE_MAP
/* AH=47h/48h: a handle's saved frame mappings (DOSBox-X EMM_SavePageMap) */
RT_ALIGNED static uint16_t saved_map[EMS_HANDLES][EMS_PHYS];
RT_ALIGNED static uint8_t saved[EMS_HANDLES];
#endif
#endif

#if RT_EMS_GUARDS
/* Store slot s at RT_EMS_STORE_PAGES - s pages after the state block: reversed,
 * as guest memory is, so consecutive store pages mapped at consecutive frame
 * pages lie as those frame pages do and share one displacement (guard()). */
static uint8_t *store(uint16_t slot)
{
    return rt_guest + 1 + RT_STATE_BYTES + (uint32_t)(RT_EMS_STORE_PAGES - slot) * RT_EMS_PAGE;
}
#else
static uint8_t *store(uint16_t slot)
{
    return rt_guest + 1 + RT_STATE_BYTES + (uint32_t)(slot - 1) * RT_EMS_PAGE;
}
#endif

/* DOSBox-X BestMatch(1): the first free run of one page, else the first of
 * the shortest; RT_EMS_PAGES when none. *largest: the longest run. */
static uint16_t free_run(uint16_t *largest)
{
    uint16_t at = RT_EMS_PAGES, best = 0xffff, k = 0;
    *largest = 0;
    while (k < RT_EMS_PAGES) {
        uint16_t first = k;
        while (k < RT_EMS_PAGES && !used[k]) {
            ++k;
        }
        uint16_t n = k - first;
        if (n > *largest) {
            *largest = n;
        }
        if (n && n < best) {
            best = n;
            at = first;
        }
        k += k < RT_EMS_PAGES;
    }
    return at;
}

#if RT_EMS_MAP_COPY
static uint8_t *frame_page(uint8_t phys)
{
    return rt_span(lin(EMS_FRAME, 0) + phys * RT_EMS_PAGE, RT_EMS_PAGE);
}
#else
/* (rt_span itself: the frame is reached here without rt_ems_touch) */
static uint8_t *frame_page(uint8_t phys)
{
    return rt_guest - (lin(EMS_FRAME, 0) + (uint32_t)(phys + 1) * RT_EMS_PAGE) + 1;
}
#endif

/* One page. Frame pages and the store share their address mod 4 (both are
 * rt_guest + 1 mod 4), so after the head bytes both run long-aligned. */
static void copy(uint8_t *d, const uint8_t *s)
{
    uint32_t n = RT_EMS_PAGE;
    while (n && ((uintptr_t)d & 3)) {
        *d++ = *s++;
        --n;
    }
#ifdef __m68k__
    if (n >= 32) {
        uint16_t k = n / 32 - 1;    /* dbra count, at most 511 */
        __asm__ volatile(
            "1:\tmove.l (%0)+,(%1)+\n\tmove.l (%0)+,(%1)+\n\t"
            "move.l (%0)+,(%1)+\n\tmove.l (%0)+,(%1)+\n\t"
            "move.l (%0)+,(%1)+\n\tmove.l (%0)+,(%1)+\n\t"
            "move.l (%0)+,(%1)+\n\tmove.l (%0)+,(%1)+\n\t"
            "dbra %2,1b"
            : "+a"(s), "+a"(d), "+d"(k) : : "memory");
    }
#else
    for (; n >= 32; n -= 32) {      /* a host build (the unit tests): the same bytes */
        for (int k = 0; k < 32; ++k) {
            *d++ = *s++;
        }
    }
#endif
    for (n &= 31; n; --n) {
        *d++ = *s++;
    }
}

#if RT_EMS_MAP_COPY
static uint8_t map(uint8_t phys, uint16_t page, uint16_t handle)
{
    if (phys >= EMS_PHYS) {
        return 0x8b;
    }
    if (page != 0xffff && (handle == 0 || handle >= EMS_HANDLES || !pages[handle])) {
        return 0x83;
    }
    if (page != 0xffff && page >= pages[handle]) {
        return 0x8a;
    }
    uint16_t slot = page == 0xffff ? 0 : page_of[handle][page] + 1;
    if (slot > RT_EMS_STORE_PAGES) {
        rt_unsupported("EMS page outside the store", 0x67, 0, 0);
        return 0;
    }
    uint8_t *frame = frame_page(phys);
    if (slot && mapped[phys] == slot) {
        /* Write-back then reload of the same page leaves the frame unchanged
         * (every remap writes back before the store is read), unless another
         * frame page holds an alias whose bytes the reload would bring in. */
        int alias = 0;
        for (int k = 0; k < EMS_PHYS; ++k) {
            alias |= k != phys && mapped[k] == slot;
        }
        if (!alias) {
            return 0;
        }
    }
    if (mapped[phys]) {
        copy(store(mapped[phys]), frame);
        mapped[phys] = 0;
    }
    if (!slot) {
        return 0;
    }
    for (int k = 0; k < EMS_PHYS; ++k) {
        if (mapped[k] == slot) {
            copy(store(slot), frame_page(k));   /* an alias's writes reach the new mapping */
        }
    }
    rt_wrote(lin(EMS_FRAME, 0) + phys * RT_EMS_PAGE, RT_EMS_PAGE);
    copy(frame, store(slot));
    mapped[phys] = slot;
    return 0;
}
#else
#if RT_EMS_MERGED_ALIASES
/* The frame pages holding live copies of slot; their number. */
static uint8_t copies(uint16_t slot, uint8_t *at)
{
    uint8_t n = 0;
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        if (slot && mapped[k] == slot && live[k]) {
            at[n++] = k;
        }
    }
    return n;
}

/* The store page takes what its live copies hold: one copy's bytes; for
 * several, where one differs from the store, that copy's byte (they equalled
 * the store when the second was made). The copies stay live and equal. */
static void merge(uint16_t slot)
{
    uint8_t at[EMS_PHYS], n = copies(slot, at);
    if (n == 1) {
        copy(store(slot), frame_page(at[0]));
    }
    if (n < 2) {
        return;
    }
    uint8_t *b = store(slot), *f[EMS_PHYS];
    for (uint8_t c = 0; c < n; ++c) {
        f[c] = frame_page(at[c]);
    }
    for (uint32_t j = 0; j < RT_EMS_PAGE; ++j) {
        uint8_t v = b[j];
        for (uint8_t c = 0; c < n; ++c) {
            uint8_t x = f[c][j];
            if (x != b[j]) {
                if (v != b[j] && v != x) {
                    /* rt_span is reversed: guest offset in the page */
                    rt_stop("EMS page written differently through two frame pages (page, offset)",
                            slot - 1, RT_EMS_PAGE - 1 - j);
                }
                v = x;
            }
        }
        if (v != b[j]) {
            b[j] = v;
            for (uint8_t c = 0; c < n; ++c) {
                f[c][j] = v;
            }
        }
    }
}

/* Every page with two or more live copies is merged (at each map call). */
static void reconcile(void)
{
    for (uint8_t p = 0; p < EMS_PHYS; ++p) {
        uint8_t at[EMS_PHYS];
        if (live[p] && copies(mapped[p], at) > 1 && at[0] == p) {
            merge(mapped[p]);
        }
    }
}

/* rt_ems_fast after a change of mapped or live: an ES access within frame page
 * k adds 0 to its base (live or unmapped: the frame), the store displacement (a
 * page with no live copy), or takes the C path (1: a live alias copies it in). */
static void refresh(void)
{
    rt_ems_cache_clear();
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        uint8_t at[EMS_PHYS];
        rt_ems_fast[k] = live[k] || !mapped[k] ? 0
                         : copies(mapped[k], at) ? 1
                         : (int32_t)(store(mapped[k]) - frame_page(k));
    }
}

/* The frame page shows its mapped page's bytes from now on: the store,
 * brought up to date from the page's live copies first. */
static void expose(uint8_t phys)
{
    if (live[phys] || !mapped[phys]) {
        return;
    }
    merge(mapped[phys]);
    rt_wrote(lin(EMS_FRAME, 0) + phys * RT_EMS_PAGE, RT_EMS_PAGE);
    copy(frame_page(phys), store(mapped[phys]));
    live[phys] = 1;
    refresh();
}

static int addresses(uint16_t seg, uint8_t phys)
{
    uint32_t first = lin(EMS_FRAME, 0) + phys * RT_EMS_PAGE;
    return lin(seg, 0) <= first + RT_EMS_PAGE - 1 && first <= lin(seg, 0xffff);
}

/* Frame page phys shows store slot (0: unmapped). */
static uint8_t map_slot(uint8_t phys, uint16_t slot)
{
    reconcile();
    if (slot && mapped[phys] == slot) {
        return 0;   /* the copies are merged: the frame page shows the page already */
    }
    uint16_t old = mapped[phys];
    if (old) {
        if (!slot) {
            expose(phys);   /* an unmapped frame page keeps the bytes it showed */
        }
        if (live[phys]) {
            uint8_t at[EMS_PHYS];
            if (copies(old, at) == 1) {
                copy(store(old), frame_page(phys));
            }       /* else merged by reconcile: the store holds them */
        }
    }
    live[phys] = 0;
    mapped[phys] = slot;
    refresh();
    if (slot && (addresses(G_DS, phys) || addresses(G_SS, phys))) {
        expose(phys);
    }
    return 0;
}

/* A failed map merges the aliases too: every map call does. */
static uint8_t map(uint8_t phys, uint16_t page, uint16_t handle)
{
    if (phys >= EMS_PHYS) {
        reconcile();
        return 0x8b;
    }
    if (page != 0xffff && (handle == 0 || handle >= EMS_HANDLES || !pages[handle])) {
        reconcile();
        return 0x83;
    }
    if (page != 0xffff && page >= pages[handle]) {
        reconcile();
        return 0x8a;
    }
    return map_slot(phys, page == 0xffff ? 0 : page_of[handle][page] + 1);
}
#else
#if RT_EMS_GUARDS
/* rt_ems_fast after every change of mapped or live. Separate and not inlined: a
 * port's sabotage returns at once. */
static void __attribute__((noinline)) refresh(void)
{
    rt_ems_cache_clear();
    /* no live frame page, no live alias (the usual case) */
    uint8_t any = live[0] | live[1] | live[2] | live[3];
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        int alias = 0;
        for (int j = 0; any && j < EMS_PHYS; ++j) {
            alias |= j != k && mapped[j] == mapped[k] && live[j];
        }
        int held = 0;
        for (int j = 0; j < EMS_PHYS; ++j) {
            held |= mapped[k] && owed[j] == mapped[k];
        }
        rt_ems_fast[k] = live[k] || !mapped[k] ? 0 : alias || held ? 1
                         : (int32_t)(store(mapped[k]) - frame_page(k));
    }
}
#endif

static uint8_t map_slot(uint8_t phys, uint16_t slot);

static uint8_t map(uint8_t phys, uint16_t page, uint16_t handle)
{
    if (phys >= EMS_PHYS) {
        return 0x8b;
    }
    if (page != 0xffff && (handle == 0 || handle >= EMS_HANDLES || !pages[handle])) {
        return 0x83;
    }
    if (page != 0xffff && page >= pages[handle]) {
        return 0x8a;
    }
#if RT_EMS_GUARDS
    uint16_t slot = page == 0xffff ? 0 : page_of[handle][page] + 1;
    if (slot > RT_EMS_STORE_PAGES) {
        rt_stop("EMS page outside the store (logical page, store pages)", page, RT_EMS_STORE_PAGES);
    }
    return map_slot(phys, slot);
#else
    return map_slot(phys, page == 0xffff ? 0 : page_of[handle][page] + 1);
#endif
}

#if RT_EMS_GUARDS
/* Frame page k's owed write-back, before its bytes are replaced or its slot's
 * store is read. Separate and not inlined: a port's sabotage returns at once. */
static void __attribute__((noinline)) settle(uint8_t k)
{
    if (owed[k]) {
        copy(store(owed[k]), frame_page(k));
        owed[k] = 0;
    }
}

/* Slot's store current: the frame page that owes it written back. */
static int settle_slot(uint16_t slot)
{
    for (uint8_t j = 0; slot && j < EMS_PHYS; ++j) {
        if (owed[j] == slot) {
            settle(j);
            return 1;
        }
    }
    return 0;
}
#endif

/* The frame page shows its mapped page's bytes from now on. */
static void expose(uint8_t phys)
{
    if (live[phys] || !mapped[phys]) {
        return;
    }
#if RT_EMS_GUARDS
    settle_slot(mapped[phys]);
    settle(phys);
#endif
    rt_wrote(lin(EMS_FRAME, 0) + phys * RT_EMS_PAGE, RT_EMS_PAGE);
    copy(frame_page(phys), store(mapped[phys]));
    live[phys] = 1;
#if RT_EMS_GUARDS
    refresh();
#endif
}

static int addresses(uint16_t seg, uint8_t phys)
{
    uint32_t first = lin(EMS_FRAME, 0) + phys * RT_EMS_PAGE;
    return lin(seg, 0) <= first + RT_EMS_PAGE - 1 && first <= lin(seg, 0xffff);
}

/* Frame page phys shows store slot (0: unmapped). */
static uint8_t map_slot(uint8_t phys, uint16_t slot)
{
    if (slot && mapped[phys] == slot) {
        /* Write-back then reload of the same page leaves the frame unchanged
         * (every remap writes back before the store is read), unless another
         * frame page holds an alias whose bytes the reload would bring in. */
        int alias = 0;
        for (int k = 0; k < EMS_PHYS; ++k) {
            alias |= k != phys && mapped[k] == slot;
        }
        if (!alias) {
            return 0;
        }
    }
    if (mapped[phys]) {
        /* an unmapped frame page keeps the bytes it showed */
        if (!slot) {
            expose(phys);
        }
        if (live[phys]) {
#if RT_EMS_GUARDS
            int alias = 0;
            for (int k = 0; k < EMS_PHYS; ++k) {
                alias |= k != phys && mapped[k] == mapped[phys];
            }
            if (slot && !alias) {
                owed[phys] = mapped[phys];      /* the frame page still holds it */
            } else {
                copy(store(mapped[phys]), frame_page(phys));
            }
#else
            copy(store(mapped[phys]), frame_page(phys));
#endif
        }
        mapped[phys] = 0;
    }
    live[phys] = 0;
    if (!slot) {
#if RT_EMS_GUARDS
        refresh();
#endif
        return 0;
    }
#if RT_EMS_GUARDS
    int held = owed[phys] == slot;      /* its bytes never left this frame page */
    if (held) {
        owed[phys] = 0;
    }
#endif
    for (int k = 0; k < EMS_PHYS; ++k) {
        if (mapped[k] == slot && live[k]) {
            copy(store(slot), frame_page(k));   /* an alias's writes reach the new mapping */
        }
    }
    mapped[phys] = slot;
#if RT_EMS_GUARDS
    live[phys] = (uint8_t)held;
    for (int k = 0; k < EMS_PHYS; ++k) {
        if (mapped[k] == slot && (addresses(G_DS, (uint8_t)k) || addresses(G_SS, (uint8_t)k))) {
            expose((uint8_t)k);
        }
    }
    refresh();
#else
    for (int k = 0; k < EMS_PHYS; ++k) {
        if (mapped[k] == slot && (addresses(G_ES, (uint8_t)k) || addresses(G_DS, (uint8_t)k) ||
                                   addresses(G_SS, (uint8_t)k))) {
            expose((uint8_t)k);
        }
    }
#endif
    return 0;
}
#endif

/* The runtime is about to touch guest a..a+n-1. Only the frame pages it meets
 * are exposed (a range may lie below or above the frame). */
void rt_ems_touch(uint32_t a, uint32_t n)
{
    uint32_t first = lin(EMS_FRAME, 0), last = first + EMS_PHYS * RT_EMS_PAGE - 1;
    if (!n || a > last || a + n - 1 < first) {
        return;
    }
    uint32_t lo = a < first ? first : a, hi = a + n - 1 > last ? last : a + n - 1;
    for (uint32_t p = (lo - first) / RT_EMS_PAGE; p <= (hi - first) / RT_EMS_PAGE; ++p) {
        expose((uint8_t)p);
    }
}

#if RT_EMS_GUARDS
/* The translator's guard: the segment >= D001h before an access
 * of `bytes` at segment:offset; bytes 0: the whole window (a string with DF
 * set). Returns the displacement the access adds to the segment's base
 * (rt_entry.s rt_ems_es, rt_ems_ds): an access within frame pages whose mapped
 * pages are in the store only (not live, no live alias) and lie as their frame
 * pages do (one displacement: consecutive slots, store()) goes to the store
 * itself, without a copy; anything else has its frame pages copied in and runs
 * on the frame (0). */
static int32_t guard(uint16_t seg, uint32_t offset, uint32_t bytes)
{
    uint32_t base = lin(seg, 0), first = lin(EMS_FRAME, 0);
    offset &= 0xffff;
    if (bytes && offset + bytes <= 0x10000) {
        uint32_t a = base + offset, z = a + bytes - 1;
        if (a >= first && z < first + EMS_PHYS * RT_EMS_PAGE) {
            uint8_t k = (uint8_t)((a - first) / RT_EMS_PAGE), last = (uint8_t)((z - first) / RT_EMS_PAGE);
#if RT_EMS_MERGED_ALIASES
            /* rt_ems_fast holds the rule (refresh) */
            int32_t d = rt_ems_fast[k];
            int same = mapped[k] && !(d & 1);
            for (uint8_t p = k + 1; same && p <= last; ++p) {
                same = mapped[p] && rt_ems_fast[p] == d;
            }
#else
            int settled = 0;
            for (uint8_t p = k; p <= last; ++p) {
                settled |= settle_slot(mapped[p]);   /* an owed slot's store made current */
            }
            if (settled) {
                refresh();
            }
            int32_t d = 0;
            int same = 1;
            for (uint8_t p = k; same && p <= last; ++p) {
                int alias = 0;
                for (int j = 0; j < EMS_PHYS; ++j) {
                    alias |= j != p && mapped[j] == mapped[p] && live[j];
                }
                int32_t dp = mapped[p] ? (int32_t)(store(mapped[p]) - frame_page(p)) : 0;
                same = mapped[p] && !live[p] && !alias && (p == k || dp == d);
                d = dp;
            }
#endif
            if (same) {
                return d;
            }
        }
    }
    if (!bytes) {
        rt_ems_touch(base, 0x10000);
    } else if (offset + bytes > 0x10000) {        /* the word at FFFFh wraps to 0 */
        rt_ems_touch(base + offset, 0x10000 - offset);
        rt_ems_touch(base, offset + bytes - 0x10000);
    } else {
        rt_ems_touch(base + offset, bytes);
    }
    return 0;
}

int32_t rt_ems_es_c(uint32_t offset, uint32_t bytes)
{
    return guard(G_ES, offset, bytes);
}

/* DS in the code the port lists, whose DS loads copy nothing in */
int32_t rt_ems_ds_c(uint32_t offset, uint32_t bytes)
{
    return guard(G_DS, offset, bytes);
}

/* Listed code left with DS at D001h or above (the translator's exit): the pages
 * its window meets are copied in, as at an unlisted load (a counted fallback). */
uint32_t rt_ems_ds_exits;

void rt_ems_ds_left(void)
{
    ++rt_ems_ds_exits;
    rt_ems_segments();
}

/* DS or SS may address the frame (a load of D001h or above, a service, an
 * interrupt's return): their pages are live while they do. */
void rt_ems_segments(void)
{
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        if (addresses(G_DS, k) || addresses(G_SS, k)) {
            expose(k);
        }
    }
}

#if !RT_EMS_MERGED_ALIASES
/* An interrupt's handler (IRQ0, IRQ 7), which production runs at any
 * instruction, may copy pages in (its DS loads) and map (a timer handler that
 * calls the game's EMS resolver). Between a guard and its
 * access (rt_ems_es, rt_ems_ds: the base on the store page, across a REP
 * string) the interrupted code needs the frame pages as they were, so with the
 * mapping as it was they are put back: a page the handler left live is written
 * back to the store and hidden, one it hid is copied in again. A mapping the
 * handler changed is the guest's, as on the PC: DS and SS then get their pages
 * (rt_ems_segments), counted in rt_ems_irq_remaps. */
static uint16_t irq_mapped[EMS_PHYS];
static uint8_t irq_live[EMS_PHYS];
static uint8_t irq_held;    /* inside the hold: rt_ems_irq_enter to rt_ems_irq_leave */
static uint16_t irq_ds;     /* the DS the handler interrupted */
uint32_t rt_ems_irq_remaps;
/* The guard caches too: the handler may fill them with its own segments
 * between an interrupted guard's reads of them, and its maps
 * and copies empty them (refresh). With the pages put back they are right
 * again and are put back; after a changed mapping they stay empty. */
static uint32_t cache_held[6];

void rt_ems_irq_enter(void)
{
    irq_held = 1;
    irq_ds = G_DS;
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        irq_mapped[k] = mapped[k];
        irq_live[k] = live[k];
    }
    for (int i = 0; i < 3; ++i) {
        cache_held[i] = rt_ems_cache_es[i];
        cache_held[3 + i] = rt_ems_cache_ds[i];
    }
}

/* Separate and not inlined: a port's sabotage returns at once. */
void __attribute__((noinline)) rt_ems_cache_restore(void)
{
    for (int i = 0; i < 3; ++i) {
        rt_ems_cache_es[i] = cache_held[i];
        rt_ems_cache_ds[i] = cache_held[3 + i];
    }
}

/* At an interrupt's return an interrupted guard or a held cache may hold a
 * store displacement: no mapped slot's store is left stale (owed). Separate and
 * not inlined: a port's sabotage returns 0 at once. */
static int __attribute__((noinline)) settle_mapped(void)
{
    int settled = 0;
    for (uint8_t j = 0; j < EMS_PHYS; ++j) {
        for (uint8_t k = 0; owed[j] && k < EMS_PHYS; ++k) {
            if (mapped[k] == owed[j]) {
                settle(j);
                settled = 1;
            }
        }
    }
    return settled;
}

void __attribute__((noinline)) rt_ems_irq_leave(void)
{
    irq_held = 0;
    int settled = settle_mapped();
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        if (mapped[k] != irq_mapped[k]) {
            ++rt_ems_irq_remaps;
            rt_ems_segments();
            return;
        }
    }
    int changed = settled;
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        changed |= live[k] != irq_live[k];
        if (live[k] && !irq_live[k]) {
            copy(store(mapped[k]), frame_page(k));
            live[k] = 0;
        }
    }
    /* rt_ems_fast follows mapped and live alone: with both as at entry the
     * handler's last refresh (if any) left it right, and the caches it emptied
     * are put back below */
    if (changed) {
        refresh();
    }
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        if (irq_live[k]) {
            expose(k);
        }
    }
    rt_ems_cache_restore();
}

/* A restore row's POP DS (the port's listed restores, the translator's segment store)
 * loaded D001h or above: inside an interrupt's handler, reloading the DS it
 * interrupted, it copies nothing. The run from the POP to the handler's
 * return accesses nothing through DS (the translator checks it), and
 * rt_ems_irq_leave gives the interrupted
 * code its pages: as they were, live or in the store for its guards, or with
 * a mapping the handler changed, DS's and SS's pages live. Anywhere else, the
 * pages are copied in as at any DS load (rt_ems_segments), counted. Separate
 * and not inlined: a port's sabotage returns at once. */
uint32_t rt_ems_restore_falls;

void __attribute__((noinline)) rt_ems_restore_c(void)
{
    if (irq_held && G_DS == irq_ds) {
        return;
    }
    ++rt_ems_restore_falls;
    rt_ems_segments();
}
#endif
#else
/* ES, DS or SS may address the frame (a load of D001h or above, a service, an
 * interrupt's return): their pages are live while they do. */
void rt_ems_segments(void)
{
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        if (addresses(G_ES, k) || addresses(G_DS, k) || addresses(G_SS, k)) {
            expose(k);
        }
    }
}
#endif

#if !RT_EMS_MERGED_ALIASES
/* Every frame page shows its mapped page (a capture). */
void rt_ems_sync(void)
{
    for (uint8_t k = 0; k < EMS_PHYS; ++k) {
        expose(k);
    }
}
#endif
#endif

void rt_int67(void)
{
#if RT_EMS_MERGED_ALIASES
    if (rt_irq0_running) {
        /* A map there would change the pages of a DS restored without a check
         * (the port's listed restores), so IRQ0's return copies nothing. */
        rt_stop("EMS call at interrupt level (function)", AH(rt_r.ax), 0);
    }
#endif
    switch (AH(rt_r.ax)) {
    case 0x40:  /* status */
        break;
    case 0x41:  /* page frame segment */
        rt_r.bx = EMS_FRAME;
        break;
    case 0x42:  /* free pages, and in DX the longest free run (DOSBox-X's "total") */
        rt_r.bx = ems_free;
        free_run(&rt_r.dx);
        break;
    case 0x43: {  /* allocate BX pages; 16 handles (DOSBox-X 200) */
        uint16_t h = 1, n = rt_r.bx, largest;
        while (h < EMS_HANDLES && pages[h]) {
            ++h;
        }
        if (!n || n > ems_free || h == EMS_HANDLES) {
            SET_AH(rt_r.ax, !n ? 0x89 : n > ems_free ? 0x88 : 0x85);
            return;
        }
#if RT_EMS_MERGED_ALIASES
        if (n > RT_EMS_STORE_PAGES) {
            rt_stop("EMS allocation larger than the store (pages, store)", n, RT_EMS_STORE_PAGES);
        }
        for (uint16_t p = 0; p < n;) {
            for (uint16_t k = free_run(&largest); p < n && k < RT_EMS_PAGES && !used[k]; ++k) {
                if (k >= RT_EMS_STORE_PAGES) {
                    rt_stop("EMS page outside the store (page, store)", k, RT_EMS_STORE_PAGES);
                }
                used[k] = 1;
                page_of[h][p++] = k;
            }
        }
#else
        for (uint16_t p = 0; p < n;) {
            for (uint16_t k = free_run(&largest); p < n && k < RT_EMS_PAGES && !used[k]; ++k) {
                used[k] = 1;
                page_of[h][p++] = (uint8_t)k;
            }
        }
#endif
        pages[h] = n;
        ems_free -= n;
        rt_r.dx = h;
        break;
    }
    case 0x44:  /* map logical page BX of handle DX at frame page AL */
        SET_AH(rt_r.ax, map(AL(rt_r.ax), rt_r.bx, rt_r.dx));
        return;
#if RT_EMS_HANDLE_PAGES
    case 0x4c:  /* pages of handle DX */
        if (rt_r.dx >= EMS_HANDLES || !pages[rt_r.dx]) {
            SET_AH(rt_r.ax, 0x83);
            return;
        }
        rt_r.bx = pages[rt_r.dx];
        break;
#endif
    case 0x45:  /* release handle DX; its frame pages stay mapped */
        if (rt_r.dx == 0) {     /* DOSBox-X frees the OS's pages, outside the store */
            rt_unsupported("EMS release of handle 0", 0x67, 0, 0);
            return;
        }
        if (rt_r.dx >= EMS_HANDLES || !pages[rt_r.dx]) {
            SET_AH(rt_r.ax, 0x83);
            return;
        }
        for (uint16_t p = 0; p < pages[rt_r.dx]; ++p) {
            used[page_of[rt_r.dx][p]] = 0;
        }
        ems_free += pages[rt_r.dx];
        pages[rt_r.dx] = 0;
#if RT_EMS_SAVE_MAP
        saved[rt_r.dx] = 0;
#endif
#if RT_EMS_V4_CALLS
        for (int k = 0; k < 8; ++k) {
            names[rt_r.dx][k] = 0;
        }
#endif
        break;
#if RT_EMS_SAVE_MAP
    case 0x46:  /* version 4.0 */
        rt_r.ax = 0x0040;
        return;
    case 0x47:  /* save the frame mappings in handle DX (0: the OS's) */
    case 0x48:  /* restore them */
        if (rt_r.dx >= EMS_HANDLES || (rt_r.dx && !pages[rt_r.dx])) {
            SET_AH(rt_r.ax, 0x83);
            return;
        }
        if (AH(rt_r.ax) == 0x47) {
            if (saved[rt_r.dx]) {
                SET_AH(rt_r.ax, 0x8d);
                return;
            }
            for (int k = 0; k < EMS_PHYS; ++k) {
                saved_map[rt_r.dx][k] = mapped[k];
            }
            saved[rt_r.dx] = 1;
        } else {
            if (!saved[rt_r.dx]) {
                SET_AH(rt_r.ax, 0x8e);
                return;
            }
            saved[rt_r.dx] = 0;
            for (int k = 0; k < EMS_PHYS; ++k) {
                map_slot((uint8_t)k, saved_map[rt_r.dx][k]);
            }
        }
        break;
#endif
#if RT_EMS_V4_CALLS
    case 0x50:  /* map CX (logical, physical) word pairs at DS:SI for handle DX, in order,
                 * up to the first failure (AL=00h: physical page numbers; DOSBox-X ems.cpp) */
        if (AL(rt_r.ax) != 0) {
            rt_unsupported("EMS function", 0x67, 0, 0);
            return;
        }
        for (uint16_t k = 0; k < rt_r.cx; ++k) {
            uint16_t page = rd16(lin(G_DS, (uint16_t)(rt_r.si + 4 * k)));
            uint16_t phys = rd16(lin(G_DS, (uint16_t)(rt_r.si + 4 * k + 2)));
            uint8_t status = phys >= EMS_PHYS ? 0x8b : map((uint8_t)phys, page, rt_r.dx);
            if (status) {
                SET_AH(rt_r.ax, status);
                return;
            }
        }
        break;
    case 0x53:  /* handle DX's name, 8 bytes, AL=00h to ES:DI, AL=01h from DS:SI
                 * (DOSBox-X: any handle in use, the operating system's included) */
        if (rt_r.dx >= EMS_HANDLES || (rt_r.dx && !pages[rt_r.dx])) {
            SET_AH(rt_r.ax, 0x83);
            return;
        }
        if (AL(rt_r.ax) > 1) {
            rt_unsupported("EMS function", 0x67, 0, 0);
            return;
        }
        for (uint16_t k = 0; k < 8; ++k) {
            if (AL(rt_r.ax) == 0) {
                wr8(lin(G_ES, (uint16_t)(rt_r.di + k)), names[rt_r.dx][k]);
            } else {
                names[rt_r.dx][k] = rd8(lin(G_DS, (uint16_t)(rt_r.si + k)));
            }
        }
        break;
#endif
    default:
        rt_unsupported("EMS function", 0x67, 0, 0);
    }
    SET_AH(rt_r.ax, 0);
}

#ifdef RT_RESUME
/* The module's state for a resume (runtime.h rt_field_fn, snapshot.c). */
int rt_ems_fields(rt_field_fn *f, void *ctx, int saving)
{
    (void)saving;
    f(ctx, "ems.free", &ems_free, sizeof ems_free);
    f(ctx, "ems.pages", pages, sizeof pages);
    f(ctx, "ems.page_of", page_of, sizeof page_of);
    f(ctx, "ems.used", used, sizeof used);
    f(ctx, "ems.mapped", mapped, sizeof mapped);
#if !RT_EMS_MAP_COPY
    f(ctx, "ems.live", live, sizeof live);
#endif
#if RT_EMS_GUARDS
    f(ctx, "ems.fast", rt_ems_fast, sizeof rt_ems_fast);
    f(ctx, "ems.ds_exits", &rt_ems_ds_exits, sizeof rt_ems_ds_exits);
#if !RT_EMS_MERGED_ALIASES
    f(ctx, "ems.owed", owed, sizeof owed);
    f(ctx, "ems.irq_remaps", &rt_ems_irq_remaps, sizeof rt_ems_irq_remaps);
    f(ctx, "ems.restore_falls", &rt_ems_restore_falls, sizeof rt_ems_restore_falls);
#endif
#endif
#if RT_EMS_SAVE_MAP
    f(ctx, "ems.saved_map", saved_map, sizeof saved_map);
    f(ctx, "ems.saved", saved, sizeof saved);
#endif
#if RT_EMS_V4_CALLS
    f(ctx, "ems.names", names, sizeof names);
#endif
    return 0;
}
#endif
#endif
