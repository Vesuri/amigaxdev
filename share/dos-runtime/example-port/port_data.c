/* An example port's src/port/port_data.c (PORT.md): the reference's snapshots at the
 * program's entry as tables, in the sections the runtime's modules include. PLACEHOLDER:
 * every value; a port takes them from its entry snapshot (the IVT 0000:0000-03FF, the BDA
 * 0040:0000-00FF, the environment block) and its service log. Compiled on its own this
 * file is empty. */

#ifdef RT_PORT_DATA_MACHINE
#if RT_COMMAND_TAIL
/* PLACEHOLDER: the launch's command tail (a space, then single-character arguments one
 * space apart); port_config.h's RT_COMMAND_TAIL_HOOK may adjust it at start. */
RT_ALIGNED static char command_tail[] = " A B";
#endif
/* PLACEHOLDER: the reference shell's environment, an empty string, the count word and the
 * program path. */
static const char environment[] =
    "PATH=Z:\\\0"
    "COMSPEC=Z:\\COMMAND.COM\0"
    "\0\1\0C:\\" RT_PORT_DIR "\\" RT_PORT_EXE "\0";

/* PLACEHOLDER: every non-null interrupt vector at the entry. */
static const struct { uint8_t vector; uint16_t seg, off; } vectors[] = {
    {0x08, RT_BIOS_INT08_SEG, RT_BIOS_INT08_OFF}, {0x09, 0xf000, 0xe987},
    {0x10, 0xc000, 0x00ee}, {0x15, 0xf000, RT_BIOS_INT15_OFF}, {0x16, 0xf000, 0xcfa0},
    {0x1a, 0xf000, 0xcbc0}, {0x1c, 0xf000, 0xcbe0}, {0x20, 0xf000, 0xd0c0},
    {0x21, 0xf000, 0xd0e0}, {0x22, RT_PSP_INT22_SEG, RT_PSP_INT22_OFF},
    {0x23, RT_PSP_HANDLER_SEG, RT_PSP_INT23_OFF}, {0x24, RT_PSP_HANDLER_SEG, RT_PSP_INT24_OFF},
    {0x74, RT_BIOS_INT74_SEG, RT_BIOS_INT74_OFF},
};

#if RT_BIOS_DATA
/* PLACEHOLDER: the BIOS data area's non-zero runs (equipment, 640 KiB, the keyboard
 * buffer, text mode 3 and its CRTC base 03D4h). */
static const struct { uint16_t at; uint8_t n; uint8_t bytes[5]; } bda[] = {
    {0x410, 2, {0x67, 0x44}},
    {0x413, 2, {0x80, 0x02}},
    {0x41a, 1, {0x1e}},
    {0x41c, 1, {0x1e}},
    {0x449, 2, {0x03, 0x50}},
    {0x463, 2, {0xd4, 0x03}},
};
#endif

#if RT_BIOS_CONFIG
/* PLACEHOLDER: INT 15h AH=C0h's table at RT_BIOS_CONFIG_SEG:0000. */
static const uint8_t config_table[] = {0x08, 0x00, RT_BIOS_MODEL, 0x00, 0x01, 0x70, 0x40, 0x00, 0x00, 0x00};
#endif
#endif

#ifdef RT_PORT_DATA_PORTS
/* No high-level entries. */
#endif

#ifdef RT_PORT_DATA_DSP
/* PLACEHOLDER (with RT_DSP_CARD): DSP E2h's answers per call in turn, {the argument the
 * driver sends, the byte the reference card writes by DMA}. */
static const uint8_t e2_answer[1][2] = {{0x00, 0x00}};
#endif

#ifdef RT_PORT_DATA_VIDEO
/* PLACEHOLDER: the attribute controller's palette registers and overscan at the launch
 * (text mode 3). */
static uint8_t attr_palette[17] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07,
    0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x00,
};
#endif
