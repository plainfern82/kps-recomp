/* cversion.c - a small build id under the "V 1.02" in the Studio's About box,
 * so a screenshot says which port build it came from. (An addition to the original.)
 * KP_BUILD_ID comes from build.sh: the short git commit, plus "+" if the tree has changes. */
#include "cqd.h"
#include <string.h>

#ifndef KP_BUILD_ID
#define KP_BUILD_ID "dev"
#endif
#ifndef QD_W
#define QD_W 640
#endif
#ifndef QD_H
#define QD_H 480
#endif

extern const char *app_build;

#define PX(x, y) f[(y) * QD_W + (x)]
#define WHITE  0xFFFFFFFFu
#define LIGHT  0xFF0099CCu      /* the light blue (0,153,204) of the game's "V 1.02" */
#define RIGHT  516              /* where the "V 1.02" ends */
#define BASE   252              /* pen baseline of our line, just under it */

/* The About box ("About Kid Pix Studio..."): a white panel x 105..564 with the "V 1.02"
 * text at x 479..516, y 228..236. We need the panel edges, white around the text, and
 * the light-blue strokes of the V, 1 and 2 at fixed places; no other screen has all. */
static int on_about(const uint32_t *f){
    static const int blue[][2] = {{479,228},{485,228},{495,228},{495,236},{500,236},{513,236},{482,236},{481,233}};
    for(unsigned i = 0; i < sizeof blue / sizeof blue[0]; i++) if(PX(blue[i][0], blue[i][1]) != LIGHT) return 0;
    for(int y = 238; y <= 262; y += 4) for(int x = 470; x <= 520; x += 10) if(PX(x, y) != WHITE) return 0;
    return PX(105, 300) == WHITE && PX(564, 300) == WHITE && PX(104, 300) != WHITE && PX(565, 300) != WHITE &&
           PX(105, 440) == WHITE && PX(300, 420) == WHITE;
}

void cversion_draw(uint32_t *f){
    static int studio = -1;
    if(studio < 0) studio = !strcmp(app_build, "studio");
    if(!studio || !on_about(f)) return;
    char text[64] = "recomp "; strncat(text, KP_BUILD_ID, 40);
    int w = 0; for(const char *c = text; *c; c++) w += sys_glyph((uint8_t)*c)->advance;
    int x = RIGHT - w;
    for(const char *c = text; *c; c++){
        const SysGlyph *g = sys_glyph((uint8_t)*c);
        for(int row = 0; row < SYSFONT_ROWS; row++) for(int col = 0; col < 24; col++){
            int px = x + col - 1, py = BASE + row - SYSFONT_ASCENT;
            if(((g->row[row] >> col) & 1) && px >= 0 && px < QD_W && py >= 0 && py < QD_H) PX(px, py) = LIGHT;
        }
        x += g->advance;
    }
}
