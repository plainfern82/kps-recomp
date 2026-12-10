/* native.c - cnative.m for Windows: the program's menus in the window's menu
 * bar, and the Windows message, file and print boxes. Interface: cnative.h. */
#define UNICODE
#define _UNICODE
#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <SDL.h>
#include <SDL_syswm.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../cnative.h"

static HWND window;
static void (*on_pick)(uint32_t), (*on_quit)(void);
void native_handlers(void (*picked)(uint32_t), void (*quit)(void)){ on_pick = picked; on_quit = quit; }

/* ---- text ---- */
static void wide(unsigned cp, const char *s, wchar_t *out, int max){
    if(!MultiByteToWideChar(cp, 0, s, -1, out, max)) out[max - 1] = 0;
}
static void narrow(unsigned cp, const wchar_t *s, char *out, int max){
    if(!WideCharToMultiByte(cp, 0, s, -1, out, max, NULL, NULL)) out[max - 1] = 0;
}
void native_utf8(const char *s, char *out, int max){
    wchar_t w[2048]; wide(10000, s, w, 2048); narrow(CP_UTF8, w, out, max);
}
void native_macroman(const char *s, char *out, int max){
    wchar_t w[2048]; wide(CP_UTF8, s, w, 2048); narrow(10000, w, out, max);
}

/* ---- menus ---- */
#define MAXCMD 1024
static uint32_t choices[MAXCMD]; static int ncmd;

static HMENU build(const NMenu *all, int i){
    const NMenu *m = &all[i];
    HMENU menu = CreatePopupMenu();
    for(int k = 0; k < m->n; k++){
        const NItem *it = &m->it[k];
        if(it->text[0] == '-'){ AppendMenuW(menu, MF_SEPARATOR, 0, NULL); continue; }
        wchar_t text[96]; wide(10000, it->text, text, 80);
        if(it->key > 32 && it->key < 127){
            wchar_t key[16]; swprintf(key, 16, L"\tCtrl+%c", towupper((wchar_t)it->key)); wcscat(text, key);
        }
        UINT flags = MF_STRING | (m->on && it->on ? 0 : MF_GRAYED) | (it->mark ? MF_CHECKED : 0);
        if(it->sub){ AppendMenuW(menu, flags | MF_POPUP, (UINT_PTR)build(all, it->sub), text); continue; }
        if(ncmd >= MAXCMD) break;
        choices[ncmd] = it->choice;
        AppendMenuW(menu, flags, 100 + ncmd++, text);
    }
    return menu;
}

static void fit(void);
static HMENU bar;
void native_menu_set(const NMenu *all, int count){
    HMENU old = bar;
    ncmd = 0;
    bar = CreateMenu();
    for(int i = 0; i < count; i++){
        if(all[i].nested) continue;
        wchar_t title[40];
        if(all[i].apple) wcscpy(title, L"Kid Pix"); else wide(10000, all[i].title, title, 40);
        HMENU m = build(all, i);
        if(all[i].apple){ AppendMenuW(m, MF_SEPARATOR, 0, NULL); AppendMenuW(m, MF_STRING, 99, L"Quit"); }
        AppendMenuW(bar, MF_POPUP, (UINT_PTR)m, title);
    }
    if(window){ SetMenu(window, bar); DrawMenuBar(window); fit(); }
    if(old) DestroyMenu(old);
}

static void SDLCALL hook(void *u, void *hwnd, unsigned int msg, Uint64 wp, Sint64 lp){
    (void)u; (void)hwnd;
    if(msg == WM_COMMAND) fprintf(stderr, "[winmenu] WM_COMMAND id %d (lparam %lld, notify %d)\n", LOWORD(wp), (long long)lp, HIWORD(wp));
    if(msg != WM_COMMAND || lp || HIWORD(wp)) return;
    int id = LOWORD(wp);
    if(id == 99) fprintf(stderr, "[winmenu] quit\n"); else if(id >= 100 && id - 100 < ncmd) fprintf(stderr, "[winmenu] pick %d\n", id - 100);
    if(id == 99){ if(on_quit) on_quit(); }
    else if(id >= 100 && id - 100 < ncmd && on_pick) on_pick(choices[id - 100]);
}

/* ---- follow the system's light or dark setting ----
 * Windows draws menus light whatever the setting; there is no supported switch.
 * The popups follow once the application allows dark mode (uxtheme, by ordinal);
 * the bar is painted by hand through the messages Explorer's own windows use. */
static int dark;
static WNDPROC sdl_proc;
static HBRUSH bar_brush, hot_brush;
static int system_is_dark(void){
    DWORD v = 1, n = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &v, &n);
    return v == 0;
}
static void apply_theme(void){
    static HMODULE ux, dwm;
    if(!ux) ux = LoadLibraryW(L"uxtheme.dll");
    if(!dwm) dwm = LoadLibraryW(L"dwmapi.dll");
    dark = system_is_dark();
    if(ux){
        void (WINAPI *mode)(int) = (void (WINAPI *)(int))GetProcAddress(ux, MAKEINTRESOURCEA(135));   /* SetPreferredAppMode */
        void (WINAPI *flush)(void) = (void (WINAPI *)(void))GetProcAddress(ux, MAKEINTRESOURCEA(136)); /* FlushMenuThemes */
        BOOL (WINAPI *allow)(HWND, BOOL) = (BOOL (WINAPI *)(HWND, BOOL))GetProcAddress(ux, MAKEINTRESOURCEA(133));
        if(mode) mode(1);                                         /* AllowDark: follow the system */
        if(allow && window) allow(window, dark);
        if(flush) flush();
    }
    if(dwm && window){
        HRESULT (WINAPI *attr)(HWND, DWORD, const void *, DWORD) = (HRESULT (WINAPI *)(HWND, DWORD, const void *, DWORD))GetProcAddress(dwm, "DwmSetWindowAttribute");
        BOOL on = dark; if(attr) attr(window, 20, &on, sizeof on);   /* dark title bar */
    }
    if(window){ DrawMenuBar(window); RedrawWindow(window, NULL, NULL, RDW_FRAME | RDW_INVALIDATE); }
}

typedef struct { HMENU hmenu; HDC hdc; DWORD flags; } UahMenu;
typedef struct { DRAWITEMSTRUCT dis; UahMenu um; int position; } UahItem;

static RECT bar_rect(HWND w){
    MENUBARINFO mb = { sizeof mb }; RECT wr, r = { 0, 0, 0, 0 };
    if(GetMenuBarInfo(w, OBJID_MENU, 0, &mb) && GetWindowRect(w, &wr)){ r = mb.rcBar; OffsetRect(&r, -wr.left, -wr.top); }
    return r;
}
static void under_line(HWND w){                                  /* the 1 pixel Windows draws below the bar */
    RECT r = bar_rect(w); r.top = r.bottom; r.bottom++;
    HDC dc = GetWindowDC(w); FillRect(dc, &r, bar_brush); ReleaseDC(w, dc);
}
/* In full screen the window has no caption, and Windows then draws the bar light without asking for the
 * dark-mode messages, so the bar is painted here (between menu uses; while one is open Windows has it). */
static int in_menu;
static void paint_bar(HWND w){
    static HFONT font; static UINT font_dpi;
    HMENU m = GetMenu(w); if(!m) return;
    UINT (WINAPI *getDpi)(HWND) = (UINT (WINAPI *)(HWND))GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    BOOL (WINAPI *spi)(UINT, UINT, PVOID, UINT, UINT) = (BOOL (WINAPI *)(UINT, UINT, PVOID, UINT, UINT))GetProcAddress(GetModuleHandleW(L"user32.dll"), "SystemParametersInfoForDpi");
    UINT dpi = getDpi ? getDpi(w) : 96;
    if(!font || font_dpi != dpi){
        NONCLIENTMETRICSW nc = { sizeof nc };
        if(spi ? spi(SPI_GETNONCLIENTMETRICS, sizeof nc, &nc, 0, dpi) : SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof nc, &nc, 0)){
            if(font) DeleteObject(font); font = CreateFontIndirectW(&nc.lfMenuFont); font_dpi = dpi; }
    }
    RECT wr; GetWindowRect(w, &wr); RECT b = bar_rect(w);
    HDC dc = GetWindowDC(w); FillRect(dc, &b, bar_brush);
    HGDIOBJ old = font ? SelectObject(dc, font) : NULL;
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
    for(int i = 0, n = GetMenuItemCount(m); i < n; i++){
        RECT r; wchar_t t[80] = L"";
        if(!GetMenuItemRect(w, m, i, &r) || !GetMenuStringW(m, i, t, 80, MF_BYPOSITION)) continue;
        OffsetRect(&r, -wr.left, -wr.top);
        DrawTextW(dc, t, -1, &r, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    }
    if(old) SelectObject(dc, old);
    ReleaseDC(w, dc);
    under_line(w);
}
/* ---- keep the window the shape of the picture ----
 * The menu bar is added after the window is sized and takes rows from the client area, which left black bars
 * at the sides. Size the whole window so the part below the menu is exactly the picture's shape, and hold that
 * shape while it is dragged. */
static int asp_w, asp_h;
static BOOL adjust(RECT *r, HWND w){
    DWORD st = (DWORD)GetWindowLongPtrW(w, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(w, GWL_EXSTYLE);
    BOOL (WINAPI *forDpi)(LPRECT, DWORD, BOOL, DWORD, UINT) =
        (BOOL (WINAPI *)(LPRECT, DWORD, BOOL, DWORD, UINT))GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi");
    UINT (WINAPI *getDpi)(HWND) = (UINT (WINAPI *)(HWND))GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    if(forDpi && getDpi) return forDpi(r, st, GetMenu(w) != NULL, ex, getDpi(w));
    return AdjustWindowRectEx(r, st, GetMenu(w) != NULL, ex);
}
static int fs_want, fs_max, fs_rect[4]; static HWND fs_hwnd; static LONG_PTR fs_style;   /* full screen: wanted, on this window */
static void fit(void){
    if(!window || !asp_w || fs_hwnd == window || IsZoomed(window) || IsIconic(window)) return;
    RECT c; GetClientRect(window, &c);
    RECT r = { 0, 0, c.right, c.right * asp_h / asp_w };
    if(!adjust(&r, window)) return;
    SetWindowPos(window, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}
void native_window_aspect(int w, int h){ asp_w = w; asp_h = h; fit(); }
static void keep_shape(WPARAM edge, RECT *rc){
    RECT none = { 0, 0, 0, 0 }; adjust(&none, window);                 /* what the frame and menu add */
    int fw = none.right - none.left, fh = none.bottom - none.top;
    int cw = (rc->right - rc->left) - fw, ch = (rc->bottom - rc->top) - fh;
    if(edge == WMSZ_TOP || edge == WMSZ_BOTTOM) cw = ch * asp_w / asp_h; else ch = cw * asp_h / asp_w;
    int ow = cw + fw, oh = ch + fh;
    if(edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT) rc->left = rc->right - ow; else rc->right = rc->left + ow;
    if(edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT) rc->top = rc->bottom - oh; else rc->bottom = rc->top + oh;
}

static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp){
    if(msg == WM_ENTERMENULOOP || msg == WM_EXITMENULOOP || msg == WM_INITMENUPOPUP) fprintf(stderr, "[winmenu] msg 0x%x\n", msg);
    if(msg == WM_SETTINGCHANGE && lp && !wcscmp((const wchar_t *)lp, L"ImmersiveColorSet")) apply_theme();
    if(dark){
        if(msg == 0x91){                                         /* WM_UAHDRAWMENU */
            UahMenu *m = (UahMenu *)lp; RECT r = bar_rect(w);
            FillRect(m->hdc, &r, bar_brush); return 1;
        }
        if(msg == 0x92){                                         /* WM_UAHDRAWMENUITEM */
            UahItem *it = (UahItem *)lp; wchar_t t[80] = L"";
            GetMenuStringW(it->um.hmenu, it->position, t, 80, MF_BYPOSITION);
            FillRect(it->um.hdc, &it->dis.rcItem, (it->dis.itemState & (ODS_HOTLIGHT | ODS_SELECTED)) ? hot_brush : bar_brush);
            SetBkMode(it->um.hdc, TRANSPARENT); SetTextColor(it->um.hdc, RGB(255, 255, 255));
            DrawTextW(it->um.hdc, t, -1, &it->dis.rcItem, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            return 1;
        }
    }
    if(msg == WM_SIZING && asp_w){ keep_shape(wp, (RECT *)lp); return TRUE; }
    LRESULT r = CallWindowProcW(sdl_proc, w, msg, wp, lp);
    if(msg == WM_ENTERMENULOOP) in_menu = 1;
    if(msg == WM_EXITMENULOOP) in_menu = 0;
    if(dark && fs_hwnd == w){
        if(!in_menu && (msg == WM_NCPAINT || msg == WM_NCACTIVATE || msg == WM_EXITMENULOOP || msg == WM_SIZE || msg == WM_WINDOWPOSCHANGED)) paint_bar(w);
    } else if(dark && (msg == WM_NCPAINT || msg == WM_NCACTIVATE)) under_line(w);
    return r;
}

/* Keep a remembered rectangle on a monitor that exists now. */
static void clamp(int *r){
    RECT w = { r[0], r[1], r[0] + r[2], r[1] + r[3] };
    HMONITOR m = MonitorFromRect(&w, MONITOR_DEFAULTTONULL); MONITORINFO mi = { sizeof mi };
    int seen = 0;
    if(m && GetMonitorInfoW(m, &mi)){
        RECT i; seen = IntersectRect(&i, &w, &mi.rcWork) && i.right - i.left >= 120 && i.bottom - i.top >= 60;
    }
    if(!seen){ m = MonitorFromPoint((POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY); GetMonitorInfoW(m, &mi); }
    RECT a = mi.rcWork;
    if(r[2] > a.right - a.left) r[2] = a.right - a.left;
    if(r[3] > a.bottom - a.top) r[3] = a.bottom - a.top;
    if(!seen){ r[0] = a.left + (a.right - a.left - r[2]) / 2; r[1] = a.top + (a.bottom - a.top - r[3]) / 2; }
    if(r[0] + r[2] > a.right) r[0] = a.right - r[2];
    if(r[1] + r[3] > a.bottom) r[1] = a.bottom - r[3];
    if(r[0] < a.left) r[0] = a.left;
    if(r[1] < a.top) r[1] = a.top;
}

/* Where the window is, counting the frame and the menu bar, so the next program's window lands on it.
 * In full screen, where it will go back to. */
int native_window_rect(int *r){
    if(fs_hwnd && fs_hwnd == window){ memcpy(r, fs_rect, sizeof fs_rect); return 1; }
    RECT w; if(!window || !GetWindowRect(window, &w)) return 0;
    if(IsZoomed(window)){ WINDOWPLACEMENT p = { sizeof p }; if(GetWindowPlacement(window, &p)) w = p.rcNormalPosition; }
    r[0] = w.left; r[1] = w.top; r[2] = w.right - w.left; r[3] = w.bottom - w.top; return 1;
}
void native_window_place(void *sdl_window, const int *r0){
    int r[4]; memcpy(r, r0, sizeof r); clamp(r);
    SDL_SysWMinfo info; SDL_VERSION(&info.version);
    if(SDL_GetWindowWMInfo((SDL_Window *)sdl_window, &info) && info.subsystem == SDL_SYSWM_WINDOWS)
        SetWindowPos(info.info.win.window, NULL, r[0], r[1], r[2], r[3], SWP_NOZORDER | SWP_NOACTIVATE);
}
/* Full screen that keeps the menu bar: no caption or frame, the whole monitor, the Win32 menu still set. */
int native_fullscreen_get(void){ return fs_want; }
void native_fullscreen_set(void *sdl_window, int on){
    (void)sdl_window; fs_want = on ? 1 : 0;
    if(!window) return;
    if(on && fs_hwnd != window){
        fs_max = IsZoomed(window) != 0; if(fs_max) ShowWindow(window, SW_RESTORE);
        RECT w; GetWindowRect(window, &w);
        fs_rect[0] = w.left; fs_rect[1] = w.top; fs_rect[2] = w.right - w.left; fs_rect[3] = w.bottom - w.top;
        MONITORINFO mi = { sizeof mi }; GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi);
        fs_style = GetWindowLongPtrW(window, GWL_STYLE); fs_hwnd = window;
        SetWindowLongPtrW(window, GWL_STYLE, (fs_style & ~(LONG_PTR)(WS_OVERLAPPEDWINDOW)) | WS_POPUP);
        SetWindowPos(window, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED | SWP_NOACTIVATE);
        SetForegroundWindow(window);                       /* so the taskbar steps aside */
    } else if(!on && fs_hwnd == window){
        fs_hwnd = NULL;
        SetWindowLongPtrW(window, GWL_STYLE, fs_style);
        SetWindowPos(window, NULL, fs_rect[0], fs_rect[1], fs_rect[2], fs_rect[3], SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE);
        if(fs_max) ShowWindow(window, SW_MAXIMIZE);
    }
}
void native_window_ready(void *sdl_window){
    SDL_SysWMinfo info; SDL_VERSION(&info.version);
    if(!SDL_GetWindowWMInfo((SDL_Window *)sdl_window, &info) || info.subsystem != SDL_SYSWM_WINDOWS) return;
    window = info.info.win.window; fs_hwnd = NULL;       /* a new window is never in full screen yet */
    SDL_SetWindowsMessageHook((SDL_WindowsMessageHook)hook, NULL);
    if(!bar_brush){ bar_brush = CreateSolidBrush(RGB(43, 43, 43)); hot_brush = CreateSolidBrush(RGB(70, 70, 70)); }
    sdl_proc = (WNDPROC)SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)proc);   /* every new window */
    apply_theme();
}

static void dump(HMENU m, int depth){
    int n = GetMenuItemCount(m);
    for(int i = 0; i < n; i++){
        wchar_t w[96] = L""; GetMenuStringW(m, i, w, 96, MF_BYPOSITION);
        if(!w[0]) continue;
        char s[200]; narrow(CP_UTF8, w, s, 200);
        UINT st = GetMenuState(m, i, MF_BYPOSITION);
        fprintf(stderr, "[menu] %*s%s%s%s\n", depth * 2, "", s, st & MF_GRAYED ? " (off)" : "", st & MF_CHECKED ? " (checked)" : "");
        if(GetSubMenu(m, i)) dump(GetSubMenu(m, i), depth + 1);
    }
}
void native_menu_dump(void){ if(bar) dump(bar, 0); }

static int find_item(HMENU m, const wchar_t *prefix){
    int n = GetMenuItemCount(m);
    for(int i = 0; i < n; i++){
        wchar_t w[96] = L""; GetMenuStringW(m, i, w, 96, MF_BYPOSITION);
        if(!wcsncmp(w, prefix, wcslen(prefix))) return i;
    }
    return -1;
}
int native_menu_perform(const char *menu, const char *item){
    if(!bar) return 0;
    wchar_t w[96]; wide(CP_UTF8, !strcmp(menu, "app") ? "Kid Pix" : menu, w, 96);
    int i = find_item(bar, w); if(i < 0) return 0;
    HMENU m = GetSubMenu(bar, i);
    char path[256]; snprintf(path, sizeof path, "%s", item);
    for(char *part = strtok(path, ">"); part && m; part = strtok(NULL, ">")){
        wide(CP_UTF8, part, w, 96);
        i = find_item(m, w);
        if(i < 0 || GetMenuState(m, i, MF_BYPOSITION) & MF_GRAYED) return 0;
        if(GetSubMenu(m, i)){ m = GetSubMenu(m, i); continue; }
        UINT id = GetMenuItemID(m, i);
        if(id == 99){ if(on_quit) on_quit(); } else if(on_pick) on_pick(choices[id - 100]);
        return 1;
    }
    return 0;
}
void native_no_fullscreen(void){}          /* the menu bar is part of the window */

/* ---- message and file boxes. KPALERT / KPPANEL answer them unseen. ---- */
int native_dialogs_on(const char *testvar){
    const char *v = getenv("SDL_VIDEODRIVER");
    return !(v && !strcmp(v, "dummy")) || getenv(testvar) != NULL;
}

int native_alert(const char *text, const char **buttons, int n, int def, int cancel){
    const char *answer = getenv("KPALERT");
    fprintf(stderr, "[alert] %s |", text);
    for(int i = 0; i < n; i++) fprintf(stderr, " %s%s", buttons[i], i == def ? "*" : "");
    fprintf(stderr, "\n");
    if(answer){
        for(int i = 0; i < n; i++) if(!strcmp(buttons[i], answer)) return i;
        return def;
    }
    wchar_t message[600], labels[8][64]; TASKDIALOG_BUTTON b[8];
    wide(CP_UTF8, text, message, 600);
    if(n > 8) n = 8;
    for(int i = 0; i < n; i++){ wide(CP_UTF8, buttons[i], labels[i], 64); b[i].nButtonID = 100 + i; b[i].pszButtonText = labels[i]; }
    TASKDIALOGCONFIG c = { 0 };
    c.cbSize = sizeof c; c.hwndParent = window; c.pszWindowTitle = L"Kid Pix"; c.pszContent = message;
    c.cButtons = n; c.pButtons = b; c.nDefaultButton = 100 + def;
    c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    HRESULT (WINAPI *show)(const TASKDIALOGCONFIG *, int *, int *, BOOL *) = NULL;
    HMODULE cc = LoadLibraryW(L"comctl32.dll");
    if(cc) show = (void *)GetProcAddress(cc, "TaskDialogIndirect");
    int got = 0;
    if(!show || show(&c, &got, NULL, NULL) != S_OK){
        fprintf(stderr, "[alert] the task dialog is not available\n");
        return cancel >= 0 ? cancel : def;
    }
    return got >= 100 && got < 100 + n ? got - 100 : (cancel >= 0 ? cancel : def);
}

static int test_panel(char *out, int max){
    snprintf(out, max, "%s", getenv("KPPANEL"));
    return out[0] != 0;
}

static IShellItem *item_for(const char *path){
    wchar_t w[MAX_PATH], full[MAX_PATH]; wide(CP_UTF8, path, w, MAX_PATH);
    if(!GetFullPathNameW(w, MAX_PATH, full, NULL)) return NULL;
    IShellItem *it = NULL;
    SHCreateItemFromParsingName(full, NULL, &IID_IShellItem, (void **)&it);
    return it;
}

static int file_box(int save, const char *title, const char *name, const char *dir,
                    const char **places, int nplaces, char *out, int max){
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IFileDialog *d = NULL;
    if(CoCreateInstance(save ? &CLSID_FileSaveDialog : &CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                        save ? &IID_IFileSaveDialog : &IID_IFileOpenDialog, (void **)&d) != S_OK) return 0;
    wchar_t w[300];
    if(title){ wide(CP_UTF8, title, w, 300); IFileDialog_SetTitle(d, w); }
    if(name){ wide(CP_UTF8, name, w, 300); IFileDialog_SetFileName(d, w); }
    IShellItem *start = item_for(dir);
    if(start){ IFileDialog_SetFolder(d, start); IShellItem_Release(start); }
    for(int i = 0; i < nplaces; i++){
        IShellItem *p = item_for(places[i]);
        if(p){ IFileDialog_AddPlace(d, p, FDAP_BOTTOM); IShellItem_Release(p); }
    }
    int ok = 0;
    IShellItem *chosen = NULL;
    if(IFileDialog_Show(d, window) == S_OK && IFileDialog_GetResult(d, &chosen) == S_OK){
        LPWSTR path = NULL;
        if(IShellItem_GetDisplayName(chosen, SIGDN_FILESYSPATH, &path) == S_OK){
            narrow(CP_UTF8, path, out, max); CoTaskMemFree(path);
            for(char *p = out; *p; p++) if(*p == '\\') *p = '/';
            ok = 1;
        }
        IShellItem_Release(chosen);
    }
    IFileDialog_Release(d);
    return ok;
}

int native_save_panel(const char *title, const char *name, const char *dir, char *out, int max){
    fprintf(stderr, "[panel] save \"%s\" in %s\n", name, dir);
    if(getenv("KPPANEL")) return test_panel(out, max);
    return file_box(1, title, name, dir, NULL, 0, out, max);
}
int native_open_panel(const char *dir, const char **names, const char **places, int n, char *out, int max){
    (void)names;                                  /* the folders go in the side bar */
    fprintf(stderr, "[panel] open in %s (%d places)\n", dir, n);
    if(getenv("KPPANEL")) return test_panel(out, max);
    return file_box(0, NULL, NULL, dir, places, n, out, max);
}

/* ---- printing. The program's own box picks the size here. ---- */
int native_print_on(void){
    return !getenv("KPPRINT") && native_dialogs_on("KPPRINTPANEL");
}
int native_print_has_sizes(void){ return 0; }
void native_print(const char *bmp){
    wchar_t w[MAX_PATH]; wide(CP_UTF8, bmp, w, MAX_PATH);
    HBITMAP image = (HBITMAP)LoadImageW(NULL, w, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE);
    if(!image){ fprintf(stderr, "[print] could not read the page\n"); return; }
    PRINTDLGW pd = { sizeof pd };
    pd.hwndOwner = window; pd.Flags = PD_RETURNDC | PD_NOSELECTION | PD_NOPAGENUMS;
    if(PrintDlgW(&pd)){
        DOCINFOW doc = { sizeof doc, L"Kid Pix picture" };
        BITMAP bm; GetObjectW(image, sizeof bm, &bm);
        HDC mem = CreateCompatibleDC(pd.hDC); SelectObject(mem, image);
        int pw = GetDeviceCaps(pd.hDC, HORZRES), ph = GetDeviceCaps(pd.hDC, VERTRES);
        int ww = pw, hh = MulDiv(pw, bm.bmHeight, bm.bmWidth);
        if(hh > ph){ hh = ph; ww = MulDiv(ph, bm.bmWidth, bm.bmHeight); }
        if(StartDocW(pd.hDC, &doc) > 0){
            StartPage(pd.hDC);
            SetStretchBltMode(pd.hDC, COLORONCOLOR);
            StretchBlt(pd.hDC, (pw - ww) / 2, (ph - hh) / 2, ww, hh, mem, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
            EndPage(pd.hDC); EndDoc(pd.hDC);
        }
        DeleteDC(mem); DeleteDC(pd.hDC);
    }
    DeleteObject(image);
}
