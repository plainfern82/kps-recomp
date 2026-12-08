/* cos.inc - OSDispatch (A88F): temporary memory, and the Process Manager calls
 * the Studio makes to look for its programs. The selector is on the stack.
 * Only one program ever runs here. Included by cqd.c. */
#define TEMP_FREE 0x00800000u
static void os_dispatch(void){
    int sel = pop16();
    switch(sel){
    case 0x15: { uint32_t grow = pop32(); if(grow) m68k_w32(grow, 0); ret32(TEMP_FREE); } break;   /* TempMaxMem */
    case 0x18: ret32(TEMP_FREE); break;                                                          /* TempFreeMem */
    case 0x16: ret32(0x0FF00000u); break;                                                        /* TempTopMem */
    case 0x1D: { uint32_t rc = pop32(), n = pop32();                                             /* TempNewHandle */
        uint32_t h = n <= TEMP_FREE ? mr_new_handle(n) : 0;
        if(rc) m68k_w16(rc, h ? 0 : (uint16_t)-108);
        ret32(h); } break;
    case 0x1E: case 0x1F: case 0x20: { uint32_t rc = pop32(); (void)pop32(); if(rc) m68k_w16(rc, 0); } break;
    case 0x37: { uint32_t psn = pop32(); m68k_w32(psn, 0); m68k_w32(psn + 4, 2); ret16(0); } break;   /* GetCurrentProcess */
    case 0x38: (void)pop32(); ret16((uint16_t)-600); break;                                      /* GetNextProcess: none */
    case 0x39: { uint32_t psn = pop32(); (void)pop32(); m68k_w32(psn, 0); m68k_w32(psn + 4, 2); ret16(0); } break;  /* GetFrontProcess */
    case 0x3A: SP += 8; ret16((uint16_t)-600); break;                                            /* GetProcessInformation */
    case 0x3B: (void)pop32(); ret16(0); break;                                                   /* SetFrontProcess */
    default: fprintf(stderr, "[stub] OSDispatch %x\n", sel);
    }
}
