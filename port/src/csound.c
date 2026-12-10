/* csound.c - the part of the Mac Sound Manager that Kid Pix uses: channels fed
 * with sound commands, mixed to SDL2. Samples are 8-bit unsigned mono with a
 * standard sound header.
 *
 * KPSOUNDLOG=1 logs commands; KPPCM=<path> captures the mix (s16 mono 44100). */
#include "macrecomp/m68k.h"
#include "cqd.h"
#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OUT_HZ  44100
#define RATE22K 22254.545454   /* rateCmd and freqCmd are relative to this */
#define NCHAN   5
#define NALLOC  4              /* channels SndNewChannel hands out; the last is SndPlay's own */
#define QLEN    64

typedef struct { uint8_t *pcm; uint32_t len, loop0, loop1; double hz; int note; } Sample;
typedef struct { uint16_t cmd; int16_t p1; uint32_t p2; Sample s; } Cmd;
typedef struct {
    uint32_t guest, callback;           /* SndChannelPtr and its callback routine */
    Cmd q[QLEN]; int head, tail;
    Sample voice, instr;                /* playing now; installed by soundCmd */
    double pos, hz; int playing, looping, blocking, amp;
    long left;                          /* output frames left of a timed note */
    int cb_due; uint16_t cb_cmd; int16_t cb_p1; uint32_t cb_p2;
} Chan;

static Chan ch[NCHAN];
static SDL_AudioDeviceID dev;
static uint32_t (*prev_ticks)(void);
static FILE *capture;
static int logging, cb_pending;
static const int16_t *movie_pcm;        /* the QuickTime sound track, if one is playing */
static size_t movie_len, movie_pos;
static int movie_vol;

void csound_movie(const int16_t *pcm, size_t n, size_t pos, int vol){
    if(dev) SDL_LockAudioDevice(dev);
    movie_pcm = pcm; movie_len = n; movie_pos = pos; movie_vol = vol;
    if(dev) SDL_UnlockAudioDevice(dev);
}

static void drop(Sample *s){ free(s->pcm); memset(s, 0, sizeof *s); }
static Sample dup_sample(const Sample *s){
    Sample d = *s;
    if(s->pcm){ d.pcm = malloc(s->len); memcpy(d.pcm, s->pcm, s->len); }
    return d;
}

/* Copy the samples out of guest memory: the program may reuse them at once. */
static Sample read_header(uint32_t h){
    Sample s; memset(&s, 0, sizeof s);
    if(!h) return s;
    uint32_t data = m68k_r32(h), len = m68k_r32(h + 4);
    int encode = m68k_r8(h + 20);
    if(!data) data = h + 22;
    if(encode || len == 0 || len > (4u << 20) || data + len > M.memsize){
        if(logging) fprintf(stderr, "[snd] unsupported header: encode %d len %u\n", encode, len);
        return s;
    }
    s.len = len; s.pcm = malloc(len); memcpy(s.pcm, M.mem + data, len);
    s.hz = m68k_r32(h + 8) / 65536.0;
    s.loop0 = m68k_r32(h + 12); s.loop1 = m68k_r32(h + 16);
    s.note = m68k_r8(h + 21);
    return s;
}

static void start_voice(Chan *c, Sample s, double hz, int looping){
    drop(&c->voice);
    c->voice = s; c->pos = 0; c->hz = hz; c->playing = s.pcm != NULL;
    c->looping = looping && s.loop1 > s.loop0 + 1 && s.loop1 <= s.len;
}

/* Run one command now. Called with the audio device locked (or from the mixer). */
static void execute(Chan *c, Cmd *k){
    switch(k->cmd){
    case 3:  c->playing = c->blocking = 0; c->left = 0; break;                       /* quiet */
    case 4:  for(; c->head != c->tail; c->head = (c->head + 1) % QLEN) drop(&c->q[c->head].s); break;  /* flush */
    case 13: c->cb_due = 1; c->cb_cmd = k->cmd; c->cb_p1 = k->p1; c->cb_p2 = k->p2; cb_pending = 1; break;
    case 40: case 42: {                                                              /* freqDuration, freq */
        int note = k->p2 & 0x7F;
        if(!c->instr.pcm) break;
        double hz = c->instr.hz * pow(2.0, (note - (c->instr.note ? c->instr.note : 60)) / 12.0);
        start_voice(c, dup_sample(&c->instr), hz, 1);
        c->left = 0; c->blocking = 0;
        if(k->cmd == 40){ c->left = (long)((uint16_t)k->p1 * (OUT_HZ / 2000.0)); c->blocking = 1; }
        break; }
    case 43: c->amp = k->p1 & 0xFF; break;                                           /* amp */
    case 80: drop(&c->instr); c->instr = k->s; memset(&k->s, 0, sizeof k->s); break; /* sound */
    case 81: start_voice(c, k->s, k->s.hz, 0); memset(&k->s, 0, sizeof k->s);        /* buffer */
             c->blocking = c->playing; c->left = 0; break;
    case 82: c->hz = k->p2 / 65536.0 * RATE22K; break;                               /* rate */
    default: break;
    }
}

static void mix(void *u, Uint8 *stream, int bytes){
    (void)u;
    int16_t *out = (int16_t *)stream; int n = bytes / 2;
    for(int i = 0; i < n; i++){
        int sum = 0;
        for(Chan *c = ch; c < ch + NCHAN; c++){
            if(!c->guest) continue;
            while(!c->blocking && c->head != c->tail){
                Cmd *k = &c->q[c->head]; c->head = (c->head + 1) % QLEN; execute(c, k); drop(&k->s); }
            if(!c->playing) continue;
            uint32_t p = (uint32_t)c->pos;
            uint32_t q = p + 1 < c->voice.len ? p + 1 : p;
            double f = c->pos - p;
            double v = (c->voice.pcm[p] - 128) * (1 - f) + (c->voice.pcm[q] - 128) * f;
            sum += (int)(v * c->amp);
            c->pos += c->hz / OUT_HZ;
            if(c->looping && c->pos >= c->voice.loop1) c->pos -= c->voice.loop1 - c->voice.loop0;
            if(c->pos >= c->voice.len) c->playing = c->blocking = 0;
            if(c->left > 0 && --c->left == 0) c->playing = c->blocking = 0;
        }
        if(movie_pcm && movie_pos < movie_len) sum += movie_pcm[movie_pos++] * movie_vol / 256;
        out[i] = sum > 32767 ? 32767 : sum < -32768 ? -32768 : sum;
    }
    if(capture) fwrite(out, 2, n, capture);
}

/* The Mac ran channel callbacks at interrupt time. Here they run from the
 * clock hook, which the runtime reaches on every call the program makes, so a
 * program that spins waiting for its own callback still gets it. */
static void deliver(void){
    static int inside;
    if(inside) return;
    inside = 1;
    for(Chan *c = ch; c < ch + NCHAN; c++){
        SDL_LockAudioDevice(dev);
        int due = c->cb_due; c->cb_due = 0;
        uint16_t cmd = c->cb_cmd; int16_t p1 = c->cb_p1; uint32_t p2 = c->cb_p2;
        uint32_t guest = c->guest, fn = c->callback;
        SDL_UnlockAudioDevice(dev);
        if(!due || !guest || !fn) continue;
        __typeof__(M) saved = M;
        SP -= 8; uint32_t rec = SP;
        m68k_w16(rec, cmd); m68k_w16(rec + 2, (uint16_t)p1); m68k_w32(rec + 4, p2);
        SP -= 4; m68k_w32(SP, guest);
        SP -= 4; m68k_w32(SP, rec);
        m68k_call(fn);
        if(logging) fprintf(stderr, "[snd] callback delivered\n");
        M = saved;
    }
    inside = 0;
}

static uint32_t ticks_and_callbacks(void){
    if(cb_pending){ cb_pending = 0; deliver(); }
    return prev_ticks ? prev_ticks() : 0;
}

void csound_init(void){
    logging = getenv("KPSOUNDLOG") != NULL;
    M.mem[0x260] = 7;                   /* SdVolume: the program stays silent at 0 */
    prev_ticks = mr_tick_source;
    mr_tick_source = ticks_and_callbacks;
    SDL_AudioSpec want = { 0 }, have;
    want.freq = OUT_HZ; want.format = AUDIO_S16SYS; want.channels = 1; want.samples = 512; want.callback = mix;
    if(SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if(!dev){ fprintf(stderr, "no audio: %s\n", SDL_GetError()); return; }
    const char *p = getenv("KPPCM"); if(p) capture = fopen(p, "wb");
    SDL_PauseAudioDevice(dev, 0);
}

static SDL_AudioDeviceID mic;
void csound_shutdown(void){
    if(mic) SDL_CloseAudioDevice(mic);
    if(dev) SDL_CloseAudioDevice(dev);     /* waits for the mixer to finish */
    mic = dev = 0;
    if(capture) fclose(capture);
    capture = NULL;
}
int csound_record_start(void){
    SDL_AudioSpec want = { 0 }, have;
    want.freq = 22254; want.format = AUDIO_U8; want.channels = 1; want.samples = 512;
    mic = SDL_OpenAudioDevice(NULL, 1, &want, &have, 0);
    if(!mic){ fprintf(stderr, "no microphone: %s\n", SDL_GetError()); return 0; }
    SDL_PauseAudioDevice(mic, 0);
    return 1;
}
size_t csound_record_read(uint8_t *buf, size_t max){ return mic ? SDL_DequeueAudio(mic, buf, (Uint32)max) : 0; }
void csound_record_stop(void){ if(mic) SDL_CloseAudioDevice(mic); mic = 0; }

static Chan *find(uint32_t guest){
    for(Chan *c = ch; c < ch + NCHAN; c++) if(guest && c->guest == guest) return c;
    return NULL;
}

static void ret_err(int err){ m68k_w16(SP, (uint16_t)err); M.d[0] = (uint16_t)err; }
static uint32_t pop32(void){ uint32_t v = m68k_r32(SP); SP += 4; return v; }

static void command(Chan *c, uint32_t rec, int queued){
    Cmd k; memset(&k, 0, sizeof k);
    k.cmd = m68k_r16(rec) & 0x7FFF; k.p1 = (int16_t)m68k_r16(rec + 2); k.p2 = m68k_r32(rec + 4);
    if(k.cmd == 80 || k.cmd == 81) k.s = read_header(k.p2);
    if(logging) fprintf(stderr, "[snd] %s %u p1=%d p2=%08x len=%u hz=%.0f\n",
                        queued ? "queue" : "now", k.cmd, k.p1, k.p2, k.s.len, k.s.hz);
    SDL_LockAudioDevice(dev);
    if(!queued){ execute(c, &k); drop(&k.s); }
    else {
        int next = (c->tail + 1) % QLEN;
        if(next != c->head){ drop(&c->q[c->tail].s); c->q[c->tail] = k; c->tail = next; }
        else drop(&k.s);
    }
    SDL_UnlockAudioDevice(dev);
}

int csound_trap(uint16_t w){
    switch(w){
    case 0xA807: {                       /* SndNewChannel(var chan, synth, init, userRoutine) */
        uint32_t fn = pop32(); SP += 6; uint32_t chp = pop32();
        Chan *c = NULL;
        for(int i = 0; i < NALLOC && !c; i++) if(!ch[i].guest) c = &ch[i];
        if(!dev || !c){ ret_err(-204); return 1; }
        uint32_t guest = m68k_r32(chp);
        if(!guest) guest = m68k_r32(mr_new_handle(1088));
        SDL_LockAudioDevice(dev);
        memset(c, 0, sizeof *c); c->amp = 255; c->callback = fn; c->guest = guest;
        SDL_UnlockAudioDevice(dev);
        m68k_w32(chp, guest); ret_err(0); return 1; }
    case 0xA801: {                       /* SndDisposeChannel(chan, quietNow) */
        SP += 2; Chan *c = find(pop32());
        if(c){
            SDL_LockAudioDevice(dev);
            Cmd flush = { .cmd = 4 }; execute(c, &flush);
            drop(&c->voice); drop(&c->instr); c->guest = 0; c->cb_due = 0; c->playing = 0;
            SDL_UnlockAudioDevice(dev);
        }
        ret_err(c ? 0 : -205); return 1; }
    case 0xA803: {                       /* SndDoCommand(chan, cmd, noWait) */
        SP += 2; uint32_t rec = pop32(); Chan *c = find(pop32());
        if(c) command(c, rec, 1);
        ret_err(c ? 0 : -205); return 1; }
    case 0xA804: {                       /* SndDoImmediate(chan, cmd) */
        uint32_t rec = pop32(); Chan *c = find(pop32());
        if(c) command(c, rec, 0);
        ret_err(c ? 0 : -205); return 1; }
    case 0xA805: {                       /* SndPlay(chan, sndHdl, async): a whole 'snd ' resource */
        SP += 2; uint32_t h = pop32(); uint32_t chp = pop32();
        uint32_t p = h ? m68k_r32(h) : 0;
        if(!dev || !p){ ret_err(-204); return 1; }
        Chan *c = find(chp);
        if(!c) c = &ch[NCHAN - 1];
        int fmt = m68k_r16(p), off = fmt == 1 ? 4 + 6 * m68k_r16(p + 2) : 4;
        int n = m68k_r16(p + off); off += 2;
        for(int i = 0; i < n; i++, off += 8){
            int cmd = m68k_r16(p + off) & 0x7FFF;
            if(cmd != 80 && cmd != 81) continue;
            Cmd k; memset(&k, 0, sizeof k); k.cmd = cmd; k.p2 = p + m68k_r32(p + off + 4);
            k.s = read_header(k.p2);
            if(logging) fprintf(stderr, "[snd] SndPlay %u len=%u hz=%.0f\n", cmd, k.s.len, k.s.hz);
            SDL_LockAudioDevice(dev);
            if(!c->guest){ memset(c, 0, sizeof *c); c->amp = 255; c->guest = 1; }
            k.cmd = 81; { Cmd q = { .cmd = 3 }; execute(c, &q); }
            execute(c, &k); drop(&k.s);
            SDL_UnlockAudioDevice(dev);
        }
        ret_err(0); return 1; }
    default: return 0;
    }
}
