/* cscrap.inc - the Scrap Manager: a clipboard that lasts as long as the program.
 * Included by cqd.c. */
#define SCRAP_MAX 8
static struct { uint32_t type, len; uint8_t *data; } scrap[SCRAP_MAX];
static uint32_t scrap_pict;                 /* guest copy of the picture, for DrawPicture */

/* Programs read big scraps from the Clipboard file itself, so keep one: the
 * picture, after an 8-byte type and length. */
static void scrap_file(const uint8_t *data, uint32_t len){
    FILE *f = fopen("work/clipboard", "wb"); if(!f) return;
    uint8_t head[8] = { 'P','I','C','T', len >> 24, len >> 16, len >> 8, len };
    fwrite(head, 1, 8, f); fwrite(data, 1, len, f); fclose(f);
    fs_set_file("Clipboard", "work/clipboard", len + 8);
}

/* A program spooling a picture hands DrawPicture just its 10-byte header and
 * supplies the rest through its own getPic procedure. If it is the clipboard's
 * picture, draw from our copy instead. */
static uint32_t scrap_spooled(uint32_t pich){
    if(!pich || mr_handle_size(pich) > 10) return pich;
    for(int i = 0; i < SCRAP_MAX; i++) if(scrap[i].data && scrap[i].type == 0x50494354 && scrap[i].len > 10){
        for(int k = 0; k < 10; k++) if(m68k_r8(deref(pich) + k) != scrap[i].data[k]) return pich;
        return scrap_pict ? scrap_pict : pich;
    }
    return pich;
}

static int scrap_trap(uint16_t w){
    if(w == 0xA9FC){                                        /* ZeroScrap */
        for(int i = 0; i < SCRAP_MAX; i++){ free(scrap[i].data); memset(&scrap[i], 0, sizeof scrap[i]); }
        ret32(0);
    } else if(w == 0xA9FE){                                 /* PutScrap(length, type, source) */
        uint32_t src = pop32(), type = pop32(), len = pop32();
        int i; for(i = 0; i < SCRAP_MAX && scrap[i].data && scrap[i].type != type; i++);
        if(i == SCRAP_MAX || len > M.memsize){ ret32((uint32_t)-100); return 1; }
        free(scrap[i].data); scrap[i].data = malloc(len + 1); scrap[i].type = type; scrap[i].len = len;
        for(uint32_t k = 0; k < len; k++) scrap[i].data[k] = m68k_r8(src + k);
        if(type == 0x50494354){
            scrap_file(scrap[i].data, len);
            if(!scrap_pict) scrap_pict = mr_new_handle(len);
            uint32_t d0 = M.d[0], a0 = M.a[0];
            M.a[0] = scrap_pict; M.d[0] = len; m68k_trap(0xA024);
            M.d[0] = d0; M.a[0] = a0;
            for(uint32_t k = 0; k < len; k++) m68k_w8(deref(scrap_pict) + k, scrap[i].data[k]);
        }
        ret32(0);
    } else if(w == 0xA9FD){                                 /* GetScrap(hDest, type, VAR offset) */
        uint32_t off = pop32(), type = pop32(), h = pop32();
        for(int i = 0; i < SCRAP_MAX; i++) if(scrap[i].data && scrap[i].type == type){
            if(h){
                uint32_t d0 = M.d[0], a0 = M.a[0];
                M.a[0] = h; M.d[0] = scrap[i].len; m68k_trap(0xA024);              /* SetHandleSize */
                M.d[0] = d0; M.a[0] = a0;
                for(uint32_t k = 0; k < scrap[i].len; k++) m68k_w8(deref(h) + k, scrap[i].data[k]);
            }
            if(off) m68k_w32(off, 8);                        /* where it is in the file */
            ret32(scrap[i].len); return 1;
        }
        ret32((uint32_t)-102);                              /* noTypeErr */
    } else if(w == 0xA9F9){                                 /* InfoScrap: on disk, in "Clipboard" */
        static uint32_t rec;
        if(!rec){
            rec = mr_alloc(32); const char *n = "Clipboard";
            m68k_w8(rec + 16, strlen(n)); for(size_t k = 0; k < strlen(n); k++) m68k_w8(rec + 17 + (uint32_t)k, n[k]);
            m68k_w32(rec + 12, rec + 16);
        }
        uint32_t total = 0; for(int i = 0; i < SCRAP_MAX; i++) if(scrap[i].data) total += scrap[i].len + 8;
        m68k_w32(rec, total); m68k_w32(rec + 4, 0); m68k_w16(rec + 8, 1); m68k_w16(rec + 10, 0);
        ret32(rec);
    } else return 0;
    return 1;
}
