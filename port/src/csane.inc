/* csane.inc - the parts of SANE (_FP68K, _Elems68K), the Mac's maths library, that
 * Kid Pix uses. macrecomp's own stand-in pops only the operation word: nothing is
 * computed and the operand addresses pile up on the stack until it overruns the
 * program's data. 80-bit extended is carried as a double, which is ample here. */
static double sane_load(uint32_t a, int fmt){
    switch(fmt){
    case 0x0000: {                                              /* extended */
        int se = m68k_r16(a), e = se & 0x7FFF;
        uint64_t m = (uint64_t)m68k_r32(a+2) << 32 | m68k_r32(a+6);
        double v = e == 0x7FFF ? ((m << 1) ? NAN : INFINITY) : ldexp((double)m, e - 16383 - 63);
        return se & 0x8000 ? -v : v; }
    case 0x0800: { uint64_t u = (uint64_t)m68k_r32(a) << 32 | m68k_r32(a+4); double d; memcpy(&d, &u, 8); return d; }
    case 0x1000: { uint32_t u = m68k_r32(a); float f; memcpy(&f, &u, 4); return f; }
    case 0x2000: return (int16_t)m68k_r16(a);
    case 0x2800: return (int32_t)m68k_r32(a);
    case 0x3000: return (double)(int64_t)((uint64_t)m68k_r32(a) << 32 | m68k_r32(a+4));
    }
    return 0;
}
static void sane_store(uint32_t a, int fmt, double v){
    switch(fmt){
    case 0x0000: {
        int se = signbit(v) ? 0x8000 : 0; uint64_t m = 0; double x = fabs(v);
        if(isnan(v)){ se |= 0x7FFF; m = 0x4000000000000000ull; }
        else if(isinf(v)) se |= 0x7FFF;
        else if(x != 0){ int e; double f = frexp(x, &e); m = (uint64_t)ldexp(f, 64); se |= e - 1 + 16383; }
        m68k_w16(a, se); m68k_w32(a+2, (uint32_t)(m >> 32)); m68k_w32(a+6, (uint32_t)m); } break;
    case 0x0800: { uint64_t u; memcpy(&u, &v, 8); m68k_w32(a, (uint32_t)(u >> 32)); m68k_w32(a+4, (uint32_t)u); } break;
    case 0x1000: { float f = (float)v; uint32_t u; memcpy(&u, &f, 4); m68k_w32(a, u); } break;
    case 0x2000: { double r = rint(v); m68k_w16(a, r >= -32768 && r <= 32767 ? (uint16_t)(int16_t)r : 0x8000); } break;
    case 0x2800: { double r = rint(v); m68k_w32(a, r >= -2147483648.0 && r <= 2147483647.0 ? (uint32_t)(int32_t)r : 0x80000000u); } break;
    case 0x3000: { int64_t i = (int64_t)rint(v); m68k_w32(a, (uint32_t)((uint64_t)i >> 32)); m68k_w32(a+4, (uint32_t)i); } break;
    }
}
static void sane_fp(void){
    int op = pop16(), fmt = op & 0x3800, fn = op & 0x1F;
    uint32_t dst = pop32();
    switch(fn){
    case 0x12: sane_store(dst, 0, sqrt(sane_load(dst, 0))); return;
    case 0x14: sane_store(dst, 0, rint(sane_load(dst, 0))); return;
    case 0x16: sane_store(dst, 0, trunc(sane_load(dst, 0))); return;
    case 0x0D: sane_store(dst, 0, -sane_load(dst, 0)); return;
    case 0x0F: sane_store(dst, 0, fabs(sane_load(dst, 0))); return;
    case 0x00: case 0x02: case 0x04: case 0x06: case 0x08: case 0x0A: case 0x0E: case 0x10: break;
    default: fprintf(stderr, "[stub] FP68K %04x\n", op); return;      /* others are not used */
    }
    uint32_t src = pop32();
    if(fn == 0x0E){ sane_store(dst, 0, sane_load(src, fmt)); return; }   /* to extended */
    if(fn == 0x10){ sane_store(dst, fmt, sane_load(src, 0)); return; }   /* from extended */
    double s = sane_load(src, fmt), d = sane_load(dst, 0);
    if(fn == 0x08 || fn == 0x0A){                                        /* compare dst with src */
        M.x = M.n = M.c = d < s; M.z = d == s; M.v = isnan(d) || isnan(s); return; }
    sane_store(dst, 0, fn == 0x00 ? d + s : fn == 0x02 ? d - s : fn == 0x04 ? d * s : d / s);
}
static void sane_elems(void){
    int op = pop16(); uint32_t dst = pop32(); double d = sane_load(dst, 0);
    switch(op){
    case 0x00: d = log(d); break;
    case 0x08: d = exp(d); break;
    case 0x18: d = sin(d); break;
    case 0x1A: d = cos(d); break;
    case 0x1C: d = tan(d); break;
    case 0x1E: d = atan(d); break;
    default: fprintf(stderr, "[stub] Elems68K %04x\n", op); return;
    }
    sane_store(dst, 0, d);
}
