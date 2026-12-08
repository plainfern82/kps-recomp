/* crecord.inc - SoundDispatch (A800): the sound input calls Kid Pix makes, with
 * a stand-in for the Mac's standard recording dialog. The result is a format 1
 * 'snd ' handle of 8-bit mono at 22 kHz, which the program parses itself.
 * Included by cqd.c, after csfile.inc. */
#define REC_HZ  22254
#define REC_MAX (REC_HZ * 20)

static uint32_t make_snd(const uint8_t *pcm, size_t n){
    uint32_t h = mr_new_handle((uint32_t)(42 + n)), p = deref(h);
    m68k_w16(p, 1); m68k_w16(p + 2, 1); m68k_w16(p + 4, 5); m68k_w32(p + 6, 0x80);     /* one synth: sampled */
    m68k_w16(p + 10, 1); m68k_w16(p + 12, 0x8051); m68k_w16(p + 14, 0); m68k_w32(p + 16, 20);  /* bufferCmd */
    m68k_w32(p + 20, 0); m68k_w32(p + 24, (uint32_t)n); m68k_w32(p + 28, 0x56EE8BA3);
    m68k_w32(p + 32, 0); m68k_w32(p + 36, 0); m68k_w8(p + 40, 0); m68k_w8(p + 41, 60);
    for(size_t i = 0; i < n; i++) m68k_w8(p + 42 + (uint32_t)i, pcm[i]);
    return h;
}

static int record_dialog(uint32_t *out){
    static uint8_t pcm[REC_MAX];
    static int16_t play[REC_MAX * 2];
    size_t n = 0; int recording = 0, saved = 0;
    Rect b = mkr(150, 150, 300, 490), meter = mkr(200, 170, 216, 470),
         rec = mkr(232, 170, 252, 254), stop = mkr(232, 278, 252, 362), hear = mkr(232, 386, 252, 470),
         cancel = mkr(266, 278, 286, 362), save = mkr(266, 386, 286, 470);
    for(;;){
        if(recording){
            n += csound_record_read(pcm + n, REC_MAX - n);
            if(n >= REC_MAX){ csound_record_stop(); recording = 0; }
        }
        panel(b);
        char line[96];
        snprintf(line, sizeof line, recording ? "Recording... %d.%d seconds" : n ? "Recorded %d.%d seconds" : "Press Record and speak.",
                 (int)(n / REC_HZ), (int)(n * 10 / REC_HZ % 10));
        text_at(170, 184, line);
        box_fill(meter, 1);
        box_fill(mkr(meter.top + 1, meter.left + 1, meter.bottom - 1, meter.right - 1), 0);
        int full = (int)((meter.right - meter.left - 4) * n / REC_MAX);
        if(full) box_fill(mkr(meter.top + 2, meter.left + 2, meter.bottom - 2, meter.left + 2 + full), 1);
        button(rec, "Record", 0); button(stop, "Stop", 0); button(hear, "Play", 0);
        button(cancel, "Cancel", 0); button(save, "Save", 1);
        plat_present();
        int what, msg, h, v;
        while(plat_next_event(&what, &msg, &h, &v)){
            int c = what == 3 ? msg & 0xFF : 0;
            if(c == 27 || (what == 1 && pt_in_rect(h, v, &cancel))) goto out;
            if(c == 13 || c == 3 || (what == 1 && pt_in_rect(h, v, &save))){ if(n){ saved = 1; } goto out; }
            if(what != 1) continue;
            if(pt_in_rect(h, v, &rec) && !recording){ csound_movie(NULL, 0, 0, 0); n = 0; recording = csound_record_start(); }
            if(pt_in_rect(h, v, &stop)){ if(recording) csound_record_stop(); recording = 0; csound_movie(NULL, 0, 0, 0); }
            if(pt_in_rect(h, v, &hear) && !recording && n){
                for(size_t i = 0; i < n * 2; i++) play[i] = (int16_t)((pcm[i / 2] - 128) << 8);
                csound_movie(play, n * 2, 0, 256);
            }
        }
        if(plat_quit_requested()) break;
        struct timespec ts = { 0, 8000000 }; nanosleep(&ts, NULL);
    }
out:
    if(recording){ n += csound_record_read(pcm + n, REC_MAX - n); csound_record_stop(); }
    csound_movie(NULL, 0, 0, 0);
    *out = saved ? make_snd(pcm, n) : 0;
    return saved;
}

static void sound_input_trap(void){
    uint32_t sel = M.d[0];
    if(sel == 0x08040014){                               /* SndRecord(filter, corner, quality, VAR snd) */
        uint32_t out = pop32(); SP += 12;
        static uint8_t under[QD_W * QD_H];
        int was = qd_port_to_screen();
        memcpy(under, M.mem + g_screen, sizeof under);
        show_arrow(); plat_cursor_show(1);
        uint32_t h;
        int ok = record_dialog(&h);
        memcpy(M.mem + g_screen, under, sizeof under);
        plat_present();
        qd_port_restore(was);
        m68k_w32(out, h);
        ret16(ok ? 0 : -128);
    } else if(sel == 0x05180014){                        /* SPBOpenDevice: the mic is only opened to record */
        uint32_t ref = pop32(); SP += 6; m68k_w32(ref, 1); ret16(0);
    } else if(sel == 0x021C0014){ SP += 4; ret16(0); }   /* SPBCloseDevice */
    else { fprintf(stderr, "[stub] SoundDispatch %08x\n", sel); SP += ((sel >> 24) & 0xFF) * 2; ret16(-220); }
}
