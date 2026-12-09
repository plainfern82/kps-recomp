/* font.c - csysfont.c for Windows: the stand-in system font, drawn with GDI. */
#include <windows.h>
#include <stdint.h>
#include <string.h>
#define SYSFONT_ROWS   16
#define SYSFONT_ASCENT 12
typedef struct { int advance; uint32_t row[SYSFONT_ROWS]; } SysGlyph;   /* as in cqd.h */

#define W 24
#define H SYSFONT_ROWS

const SysGlyph *sys_glyph(int ch){
    static SysGlyph g[256];
    static char made[256];
    static HDC dc;
    static uint32_t *px;
    ch &= 255;
    if(made[ch]) return &g[ch];
    made[ch] = 1;
    if(!dc){
        BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB } };
        dc = CreateCompatibleDC(NULL);
        SelectObject(dc, CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0));
        SelectObject(dc, CreateFontW(-11, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                     NONANTIALIASED_QUALITY, 0, L"Tahoma"));
        SetTextAlign(dc, TA_BASELINE | TA_LEFT);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
    }
    char byte = (char)ch;
    wchar_t u = L' ';
    MultiByteToWideChar(10000 /* Mac Roman */, 0, &byte, 1, &u, 1);
    SIZE size = { 0 };
    GetTextExtentPoint32W(dc, &u, 1, &size);
    g[ch].advance = size.cx + (ch == ' ' ? 0 : 1);          /* +1 for the thickening */
    memset(px, 0, W * H * 4);
    TextOutW(dc, 1, SYSFONT_ASCENT, &u, 1);
    GdiFlush();
    for(int y = 0; y < H; y++){
        uint32_t bits = 0;
        for(int x = 0; x < W; x++) if((px[y * W + x] & 255) > 105) bits |= 1u << x;
        g[ch].row[y] = bits | (bits << 1);
    }
    return &g[ch];
}
