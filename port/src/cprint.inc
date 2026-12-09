/* cprint.inc - the Printing Manager (PrGlue). There is no Mac printer driver:
 * the program draws its page into an offscreen port, and that picture goes to the
 * macOS print window. Headless, or with KPPRINT=<folder>, it is saved as a PNG
 * (in ~/Games/kidpix/Printed by default). Included by cqd.c. */
#define PAGE_W 576
#define PAGE_H 734
static uint32_t pr_port;
static int pr_page;

static void print_defaults(uint32_t hPrint){
    uint32_t p = deref(hPrint);
    for(int i = 0; i < 120; i++) m68k_w8(p + i, 0);
    m68k_w16(p, 3); m68k_w16(p + 4, 72); m68k_w16(p + 6, 72);
    wrect(p + 8, mkr(0, 0, PAGE_H, PAGE_W));                        /* prInfo.rPage */
    wrect(p + 16, mkr(-29, -18, PAGE_H + 29, PAGE_W + 18));         /* rPaper */
    m68k_w16(p + 62, 1); m68k_w16(p + 64, 1); m68k_w16(p + 66, 1);  /* first, last page; copies */
}

static void print_page(void){
    if(!pr_port || pr_page++) return;                              /* one file per job, whatever the copies */
    int window = native_print_on();
    const char *dir = window ? "work/print" : getenv("KPPRINT");
    if(!dir) dir = "../Printed";
    mkdir(dir, 0755);
    char png[700];
    time_t now = time(NULL); char stamp[40];
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H.%M.%S", localtime(&now));
    uint32_t keep = the_port(); set_port(pr_port); Surf s = port_surf(); set_port(keep);
#ifdef _WIN32
    snprintf(png, sizeof png, "%s/Kid Pix %s.bmp", dir, stamp);
    FILE *f = fopen(png, "wb"); if(!f) return;
    int row = (PAGE_W * 3 + 3) & ~3;
    uint32_t head[13] = { 54 + (uint32_t)row * PAGE_H, 0, 54, 40, PAGE_W, PAGE_H, 1 | 24 << 16 };
    fwrite("BM", 1, 2, f); fwrite(head, 4, 13, f);
    for(int y = PAGE_H - 1; y >= 0; y--){                          /* bottom row first, blue first */
        for(int x = 0; x < PAGE_W; x++){ const uint8_t *c = clut[px_get(&s, x, y) & 255]; uint8_t bgr[3] = { c[2], c[1], c[0] }; fwrite(bgr, 1, 3, f); }
        fwrite("\0\0\0", 1, row - PAGE_W * 3, f);
    }
    fclose(f);
#else
    char ppm[700], cmd[1600];
    snprintf(ppm, sizeof ppm, "%s/page.ppm", dir);
    FILE *f = fopen(ppm, "wb"); if(!f) return;
    fprintf(f, "P6\n%d %d\n255\n", PAGE_W, PAGE_H);
    for(int y = 0; y < PAGE_H; y++) for(int x = 0; x < PAGE_W; x++) fwrite(clut[px_get(&s, x, y) & 255], 1, 3, f);
    fclose(f);
    snprintf(png, sizeof png, "%s/Kid Pix %s.png", dir, stamp);
    if(strchr(png, '\'')) return;
    snprintf(cmd, sizeof cmd, "/usr/bin/sips -s format png '%s' --out '%s' >/dev/null 2>&1 && rm '%s'", ppm, png, ppm);
    if(system(cmd) != 0) return;
#endif
    fprintf(stderr, "[print] %s\n", png);
    if(window){ native_print(png); unlink(png); plat_reset_input(); }
}

static void print_trap(void){
    uint32_t sel = pop32();
    switch(sel){
    case 0xC8000000: case 0xD0000000: break;                         /* PrOpen, PrClose */
    case 0xBA000000: ret16(0); break;                                /* PrError */
    case 0xC0000200: (void)pop16(); break;                           /* PrSetError */
    case 0x20040480: print_defaults(pop32()); break;                 /* PrintDefault */
    case 0x52040498: (void)pop32(); retbool(0); break;               /* PrValidate: nothing changed */
    case 0x2A040484: (void)pop32(); retbool(0); break;               /* PrStlDialog: no page setup */
    case 0x32040488: (void)pop32(); retbool(1); break;               /* PrJobDialog: go ahead */
    case 0x44040410: (void)pop32(); ret32(0); break;                 /* PrJobInit */
    case 0x4A040894: SP += 8; retbool(1); break;                     /* PrDlgMain */
    case 0x04000C00: { SP += 12;                                     /* PrOpenDoc */
        if(!pr_port){ uint32_t tmp = mr_alloc(4); if(!new_gworld(tmp, 8, mkr(0, 0, PAGE_H, PAGE_W), 0)) pr_port = m68k_r32(tmp); }
        pr_page = 0; ret32(pr_port); } break;
    case 0x10000808: { SP += 8;                                      /* PrOpenPage: a clean sheet */
        if(pr_port){ uint32_t keep = the_port(); set_port(pr_port); Surf s = port_surf();
            for(int y = 0; y < PAGE_H; y++) for(int x = 0; x < PAGE_W; x++) px_put(&s, x, y, 0);
            set_port(keep); } } break;
    case 0x1800040C: SP += 4; print_page(); break;                   /* PrClosePage */
    case 0x08000484: SP += 4; break;                                 /* PrCloseDoc */
    case 0x60051480: SP += 20; break;                                /* PrPicFile */
    default: fprintf(stderr, "[stub] PrGlue %08x\n", sel);
    }
}
