/* csysfont.c - stand-in for the Mac system font (Chicago), which is neither on
 * the disc nor on a modern Mac: Geneva from the host, rendered to one bit and
 * thickened by a pixel. */
#include "cqd.h"
#include <CoreText/CoreText.h>
#include <string.h>

#define W 24
#define H SYSFONT_ROWS

const SysGlyph *sys_glyph(int ch){
    static SysGlyph g[256];
    static char made[256];
    static CTFontRef font;
    ch &= 255;
    if(made[ch]) return &g[ch];
    made[ch] = 1;
    if(!font) font = CTFontCreateWithName(CFSTR("Geneva"), 12.0, NULL);
    UInt8 byte = (UInt8)ch;
    CFStringRef s = CFStringCreateWithBytes(NULL, &byte, 1, kCFStringEncodingMacRoman, false);
    UniChar u = s && CFStringGetLength(s) ? CFStringGetCharacterAtIndex(s, 0) : ' ';
    if(s) CFRelease(s);
    CGGlyph gl = 0;
    CTFontGetGlyphsForCharacters(font, &u, &gl, 1);
    CGSize adv;
    CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, &gl, &adv, 1);
    g[ch].advance = (int)(adv.width + 0.5) + (ch == ' ' ? 0 : 1);    /* +1 for the thickening */

    uint8_t px[W * H];
    memset(px, 0, sizeof px);
    CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
    CGContextRef c = CGBitmapContextCreate(px, W, H, 8, W, gray, (CGBitmapInfo)kCGImageAlphaNone);
    CGColorSpaceRelease(gray);
    if(!c) return &g[ch];
    CGContextSetGrayFillColor(c, 1.0, 1.0);
    CGContextSetShouldSmoothFonts(c, false);
    CGPoint at = CGPointMake(1, H - SYSFONT_ASCENT);
    CTFontDrawGlyphs(font, &gl, &at, 1, c);
    CGContextRelease(c);
    for(int y = 0; y < H; y++){
        uint32_t bits = 0;
        for(int x = 0; x < W; x++) if(px[y * W + x] > 105) bits |= 1u << x;
        g[ch].row[y] = bits | (bits << 1);                           /* column 0 is one left of the pen */
    }
    return &g[ch];
}
