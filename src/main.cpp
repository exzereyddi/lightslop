#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#ifndef EM_SETBKCOLOR
#define EM_SETBKCOLOR 0x0432
#endif
#ifndef EM_SETTEXTCOLOR
#define EM_SETTEXTCOLOR 0x0434
#endif
#include <shellapi.h>
#include <windowsx.h>
#include <commctrl.h>
#include <objbase.h>
#include <shlobj.h>
#include <commdlg.h>
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")
#include <string>
#include <vector>
#include <ctime>
#include <cmath>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comctl32.lib")

#define IDI_APP 1
#define IDD_SETTINGS 100
#define IDC_TABS 1000

static const wchar_t* kAppName   = L"LightSlop";
static const wchar_t* kRegPath   = L"Software\\LightSlop";
static const wchar_t* kLegacyRegPath = L"Software\\Kadr";

enum { ID_TRAY = 1 };
enum {
    IDM_CAPTURE     = 101,
    IDM_FULLSCREEN  = 102,
    IDM_SETTINGS    = 103,
    IDM_ABOUT       = 104,
    IDM_HELP        = 105,
    IDM_EXIT        = 106,
    IDM_LANG        = 107,
};
enum { HK_CAPTURE = 1, HK_FULLSCREEN = 2 };
enum { WM_TRAYICON = WM_APP + 1 };

static HHOOK g_llHook = nullptr;
static HHOOK g_llMouse = nullptr;

static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam);

static void EnsureRebindHooks() {
    if (!g_llHook)
        g_llHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc,
                                     GetModuleHandleW(nullptr), 0);
    if (!g_llMouse)
        g_llMouse = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc,
                                      GetModuleHandleW(nullptr), 0);
}

static void RegisterCaptureHotkeys(HWND hwnd);
static void UnregisterCaptureHotkeys(HWND hwnd);

struct Settings {
    bool saveCursor      = true;
    bool notify          = true;
    bool rememberRect    = false;
    bool jpeg            = false;
    int  jpegQuality     = 50;
    bool hotkeyCapture   = true;
    bool hotkeyFull      = true;
    int  penSmooth       = 30;
    DWORD hkCapVk        = VK_SNAPSHOT;
    DWORD hkCapMods      = 0;
    DWORD hkFullVk       = VK_SNAPSHOT;
    DWORD hkFullMods     = MOD_SHIFT;
    int  lang            = 0;
    int  theme           = 0;
    RECT lastRect        = {0, 0, 0, 0};
};

static Settings g_set;
static Settings g_setSnapshot;


static const wchar_t* T(const wchar_t* ru, const wchar_t* en) {
    return g_set.lang ? en : ru;
}
static HWND g_hwndMain = nullptr;
static HWND g_hwndOverlay = nullptr;
static HICON g_hIcon = nullptr;
static NOTIFYICONDATAW g_nid = {};
static bool g_trayAdded = false;
static int g_cursorBaseSize = 32;
static std::wstring g_cursorPath;



static DWORD RegReadDword(const wchar_t* name, DWORD def) {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegPath, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return def;
    DWORD v = def, type = 0, size = sizeof(v);
    RegQueryValueExW(key, name, nullptr, &type, (LPBYTE)&v, &size);
    RegCloseKey(key);
    return (type == REG_DWORD) ? v : def;
}

static void RegWriteDword(const wchar_t* name, DWORD v) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegPath, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;
    RegSetValueExW(key, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
    RegCloseKey(key);
}

static void LoadSettings() {
    {
        bool needCopy = false;
        HKEY probe;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegPath, 0, KEY_READ, &probe) != ERROR_SUCCESS) {
            needCopy = true;
        } else {
            DWORD vc = 0;
            RegQueryInfoKeyW(probe, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                             &vc, nullptr, nullptr, nullptr, nullptr);
            if (vc == 0) needCopy = true;
            RegCloseKey(probe);
        }
        if (needCopy) {
            HKEY src;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, kLegacyRegPath, 0, KEY_READ, &src) == ERROR_SUCCESS) {
                HKEY dst;
                if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegPath, 0, nullptr, 0,
                                    KEY_WRITE, nullptr, &dst, nullptr) == ERROR_SUCCESS) {
                    DWORD idx = 0;
                    wchar_t name[256];
                    BYTE data[8192];
                    DWORD type = 0, size;
                    while (true) {
                        size = sizeof(data);
                        DWORD nlen = 256;
                        LONG r = RegEnumValueW(src, idx++, name, &nlen, nullptr, &type, data, &size);
                        if (r == ERROR_NO_MORE_ITEMS || r != ERROR_SUCCESS) break;
                        RegSetValueExW(dst, name, 0, type, data, size);
                    }
                    RegCloseKey(dst);
                }
                RegCloseKey(src);
            }
        }
    }
    g_set.saveCursor    = RegReadDword(L"SaveCursor", 1) != 0;
    g_set.notify        = RegReadDword(L"Notify", 1) != 0;
    g_set.rememberRect  = RegReadDword(L"RememberRect", 0) != 0;
    g_set.jpeg          = RegReadDword(L"FormatJpeg", 0) != 0;
    g_set.jpegQuality   = (int)RegReadDword(L"JpegQuality", 50);
    g_set.hotkeyCapture = RegReadDword(L"HotkeyCapture", 1) != 0;
    g_set.hotkeyFull    = RegReadDword(L"HotkeyFull", 1) != 0;
    g_set.penSmooth     = (int)RegReadDword(L"PenSmooth", 30);
    g_set.hkCapVk       = RegReadDword(L"HkCapVk", VK_SNAPSHOT);
    g_set.hkCapMods     = RegReadDword(L"HkCapMods", 0);
    g_set.hkFullVk      = RegReadDword(L"HkFullVk", VK_SNAPSHOT);
    g_set.hkFullMods    = RegReadDword(L"HkFullMods", MOD_SHIFT);
    g_set.lang          = (int)RegReadDword(L"Lang", 0);
    g_set.theme         = (int)RegReadDword(L"Theme", 0);
    RECT r = {0,0,0,0};
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegPath, 0, KEY_READ, &key) == ERROR_SUCCESS) {
        DWORD type = 0, size = sizeof(r);
        if (RegQueryValueExW(key, L"LastRect", nullptr, &type, (LPBYTE)&r, &size) != ERROR_SUCCESS || type != REG_BINARY)
            r = {0,0,0,0};
        RegCloseKey(key);
    }
    g_set.lastRect = r;
}

static void SaveSettings() {
    RegWriteDword(L"SaveCursor", g_set.saveCursor);
    RegWriteDword(L"Notify", g_set.notify);
    RegWriteDword(L"RememberRect", g_set.rememberRect);
    RegWriteDword(L"FormatJpeg", g_set.jpeg);
    RegWriteDword(L"JpegQuality", (DWORD)g_set.jpegQuality);
    RegWriteDword(L"HotkeyCapture", g_set.hotkeyCapture);
    RegWriteDword(L"HotkeyFull", g_set.hotkeyFull);
    RegWriteDword(L"PenSmooth", (DWORD)g_set.penSmooth);
    RegWriteDword(L"HkCapVk", g_set.hkCapVk);
    RegWriteDword(L"HkCapMods", g_set.hkCapMods);
    RegWriteDword(L"HkFullVk", g_set.hkFullVk);
    RegWriteDword(L"HkFullMods", g_set.hkFullMods);
    RegWriteDword(L"Lang", (DWORD)g_set.lang);
    RegWriteDword(L"Theme", (DWORD)g_set.theme);
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegPath, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(key, L"LastRect", 0, REG_BINARY, (const BYTE*)&g_set.lastRect, sizeof(g_set.lastRect));
        RegCloseKey(key);
    }
}



static void LoadCursorInfo() {
    g_cursorBaseSize = 32;
    g_cursorPath.clear();
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        DWORD v = 32, type = 0, size = sizeof(v);
        if (RegQueryValueExW(key, L"CursorBaseSize", nullptr, &type, (LPBYTE)&v, &size) == ERROR_SUCCESS && type == REG_DWORD)
            g_cursorBaseSize = (int)v;
        wchar_t buf[MAX_PATH] = {};
        DWORD cch = MAX_PATH * sizeof(wchar_t);
        if (RegQueryValueExW(key, L"Arrow", nullptr, &type, (LPBYTE)buf, &cch) == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ))
            g_cursorPath = buf;
        RegCloseKey(key);
    }
    if (g_cursorBaseSize < 16) g_cursorBaseSize = 32;
    if (g_cursorBaseSize > 512) g_cursorBaseSize = 512;
}



static HBITMAP CreateDib32(int w, int h) {
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; 
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, nullptr, nullptr, 0);
}

static HBITMAP CaptureScreen(const RECT& rc) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return nullptr;
    HDC hdcScreen = GetDC(nullptr);
    if (!hdcScreen) return nullptr;
    HBITMAP hbmp = CreateDib32(w, h); 
    if (!hbmp) { ReleaseDC(nullptr, hdcScreen); return nullptr; }
    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    HGDIOBJ old = SelectObject(hdcMem, hbmp);
    BOOL ok = BitBlt(hdcMem, 0, 0, w, h, hdcScreen, rc.left, rc.top, SRCCOPY | CAPTUREBLT);
    SelectObject(hdcMem, old);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);
    if (!ok) {
        DeleteObject(hbmp);
        return nullptr;
    }
    return hbmp;
}

static POINT g_cursorAtHotkey = {0, 0}; 
static bool  g_cursorAtHotkeyValid = false;
static HICON g_cursorFrozen = nullptr;   

static void FreezeCursorAtHotkey() {
    CURSORINFO ci = { sizeof(ci) };
    if (!(GetCursorInfo(&ci) && ci.hCursor)) return;
    g_cursorAtHotkey = ci.ptScreenPos;
    g_cursorAtHotkeyValid = true;
    if (g_cursorFrozen) { DestroyIcon(g_cursorFrozen); g_cursorFrozen = nullptr; }
    g_cursorFrozen = CopyIcon(ci.hCursor);
}

static void DrawCursorOn(HBITMAP hbmp, const RECT& rc) {
    if (!g_set.saveCursor) return;
    HDC hdc = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(hdc, hbmp);
    {
    CURSORINFO ci = { sizeof(ci) };
    BOOL showing = GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor;
    HICON useIcon = g_cursorFrozen;
    if (!useIcon && showing) useIcon = ci.hCursor;
    if (!useIcon) {
        SelectObject(hdc, old); DeleteDC(hdc); return;
    }
    int size = g_cursorBaseSize;
    int sx = g_cursorAtHotkeyValid ? g_cursorAtHotkey.x : ci.ptScreenPos.x;
    int sy = g_cursorAtHotkeyValid ? g_cursorAtHotkey.y : ci.ptScreenPos.y;
    int x = sx - rc.left;
    int y = sy - rc.top;

    int hsX = 0, hsY = 0;
    HICON hIcon = useIcon;
    bool extracted = false;

    ICONINFO ii = {};
    if (GetIconInfo(hIcon, &ii)) {
        hsX = ii.xHotspot;
        hsY = ii.yHotspot;

        int canon = 32;
        if (ii.hbmColor || ii.hbmMask) {
            BITMAP bm = {};
            HBITMAP hb = ii.hbmColor ? ii.hbmColor : ii.hbmMask;
            if (GetObject(hb, sizeof(bm), &bm)) {
                int hh = (ii.hbmColor) ? bm.bmHeight : bm.bmHeight / 2;
                if (hh > 0) canon = hh;
            }
        }
        if (hsX == 0 && hsY == 0) {
            hsX = (canon > 0) ? 1 : 0;
            hsY = (canon > 0) ? 1 : 0;
        }
        if (canon > 0 && canon != size) {
            hsX = MulDiv(hsX, size, canon);
            hsY = MulDiv(hsY, size, canon);
        }
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
    }

    x -= hsX;
    y -= hsY;

    if (x + size >= 0 && y + size >= 0 && x <= (rc.right - rc.left) && y <= (rc.bottom - rc.top))
        DrawIconEx(hdc, x, y, hIcon, size, size, 0, nullptr, DI_NORMAL);

    if (extracted && hIcon)
        DestroyIcon(hIcon);
    }
    SelectObject(hdc, old);
    DeleteDC(hdc);
}



static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid);
static std::wstring ScreenshotsDir();

static std::wstring MakeShotPath() {
    wchar_t name[64];
    SYSTEMTIME st;
    GetLocalTime(&st);
    swprintf(name, 64, L"Screenshot_%04d-%02d-%02d_%02d%02d%02d.%s",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
             g_set.jpeg ? L"jpg" : L"png");
    return ScreenshotsDir() + L"\\" + name;
}

static bool SaveHBitmap(HBITMAP hbmp, const std::wstring& path, bool jpeg, int quality) {
    using namespace Gdiplus;
    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &gsi, nullptr) != Ok) return false;

    bool ok = false;
    {
        Bitmap* bmp = Bitmap::FromHBITMAP(hbmp, nullptr);
        if (bmp) {
            CLSID clsid;
            if (jpeg) {
                if (GetEncoderClsid(L"image/jpeg", &clsid) < 0) {
                    delete bmp;
                } else {
                    EncoderParameters ep = {};
                    ep.Count = 1;
                    ep.Parameter[0].Guid = EncoderQuality;
                    ep.Parameter[0].Type = EncoderParameterValueTypeLong;
                    ep.Parameter[0].NumberOfValues = 1;
                    ULONG q = (ULONG)quality;
                    if (q < 1) q = 1;
                    if (q > 100) q = 100;
                    ep.Parameter[0].Value = &q;
                    ok = bmp->Save(path.c_str(), &clsid, &ep) == Ok;
                    delete bmp;
                }
            } else {
                if (GetEncoderClsid(L"image/png", &clsid) < 0) {
                    delete bmp;
                } else {
                    ok = bmp->Save(path.c_str(), &clsid, nullptr) == Ok;
                    delete bmp;
                }
            }
        }
    }
    GdiplusShutdown(token);
    return ok;
}

static HBITMAP LoadHBitmapFromFile(const std::wstring& path) {
    using namespace Gdiplus;
    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &gsi, nullptr) != Ok) return nullptr;
    HBITMAP out = nullptr;
    {
        Bitmap* bmp = Bitmap::FromFile(path.c_str(), FALSE);
        if (bmp && bmp->GetLastStatus() == Ok) {
            bmp->GetHBITMAP(Color(0, 0, 0, 0), &out);
        }
        delete bmp;
    }
    GdiplusShutdown(token);
    return out;
}

static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid) {
    using namespace Gdiplus;
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    ImageCodecInfo* info = (ImageCodecInfo*)malloc(size);
    if (!info) return -1;
    GetImageEncoders(num, size, info);
    int found = -1;
    for (UINT i = 0; i < num; i++) {
        if (wcscmp(info[i].MimeType, format) == 0) { found = (int)i; break; }
    }
    if (found >= 0) *pClsid = info[found].Clsid;
    free(info);
    return found;
}

static void CopyToClipboard(HBITMAP hbmp) {
    if (!hbmp) return;
    BITMAP bm = {};
    if (!GetObject(hbmp, sizeof(bm), &bm)) return;
    int w = bm.bmWidth, h = bm.bmHeight;
    
    size_t hdrSize = sizeof(BITMAPINFOHEADER);
    size_t imgSize = (size_t)w * h * 4;
    size_t total = hdrSize + imgSize;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, total);
    if (!hMem) return;
    auto* mem = (BYTE*)GlobalLock(hMem);
    if (!mem) { GlobalFree(hMem); return; }
    auto* bi = (BITMAPINFOHEADER*)mem;
    memset(bi, 0, hdrSize);
    bi->biSize = sizeof(BITMAPINFOHEADER);
    bi->biWidth = w;
    bi->biHeight = h; 
    bi->biPlanes = 1;
    bi->biBitCount = 32;
    bi->biCompression = BI_RGB;
    bi->biSizeImage = (DWORD)imgSize;

    HDC hdc = CreateCompatibleDC(nullptr);
    BITMAPINFO bmi = {};
    bmi.bmiHeader = *bi;
    
    if (!GetDIBits(hdc, hbmp, 0, h, mem + hdrSize, &bmi, DIB_RGB_COLORS)) {
        
        memset(mem + hdrSize, 0, imgSize);
    }
    DeleteDC(hdc);
    GlobalUnlock(hMem);

    if (!OpenClipboard(nullptr)) { GlobalFree(hMem); return; }
    EmptyClipboard();
    if (!SetClipboardData(CF_DIB, hMem)) GlobalFree(hMem);
    CloseClipboard();
}

static HBITMAP CropBitmap(HBITMAP src, const RECT& rc) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0 || !src) return nullptr;
    
    using namespace Gdiplus;
    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &gsi, nullptr) != Ok) return nullptr;
    HBITMAP out = nullptr;
    {
        Bitmap* full = Bitmap::FromHBITMAP(src, nullptr);
        if (full) {
            Rect r(rc.left, rc.top, w, h);
            Bitmap* part = full->Clone(r, PixelFormat24bppRGB);
            if (part) {
                part->GetHBITMAP(Color(0, 0, 0), &out);
                delete part;
            }
            delete full;
        }
    }
    GdiplusShutdown(token);
    return out;
}

static void NotifyCopied() {
    if (!g_set.notify) return;
    g_nid.uFlags = NIF_INFO;
    wcscpy_s(g_nid.szInfo, T(L"Скопировано в буфер обмена", L"Copied to clipboard"));
    wcscpy_s(g_nid.szInfoTitle, kAppName);
    g_nid.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    MessageBeep(MB_ICONINFORMATION);
}

static std::wstring NextScreenshotPath();

static void SaveAndNotify(HBITMAP hbmp, const RECT& rc) {
    DrawCursorOn(hbmp, rc);
    bool savedNotified = false;

    if (GetKeyState(VK_CONTROL) & 0x8000) {
        std::wstring path = MakeShotPath();
        wchar_t file[MAX_PATH] = {};
        wcscpy_s(file, path.substr(path.find_last_of(L'\\') + 1).c_str());
        OPENFILENAMEW ofn = { sizeof(ofn) };
        ofn.hwndOwner = g_hwndMain;
        ofn.lpstrFilter = g_set.jpeg
            ? (g_set.lang ? L"JPEG\0*.jpg\0All\0*.*\0" : L"JPEG\0*.jpg\0Все\0*.*\0")
            : (g_set.lang ? L"PNG\0*.png\0All\0*.*\0" : L"PNG\0*.png\0Все\0*.*\0");
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = g_set.jpeg ? L"jpg" : L"png";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        if (GetSaveFileNameW(&ofn))
            SaveHBitmap(hbmp, file, g_set.jpeg, g_set.jpegQuality);
        CopyToClipboard(hbmp);
    } else {
        std::wstring path = NextScreenshotPath();
        bool saved = SaveHBitmap(hbmp, path, g_set.jpeg, g_set.jpegQuality);
        if (saved && g_set.notify) {
            g_nid.uFlags = NIF_INFO;
            std::wstring file = path.substr(path.find_last_of(L'\\') + 1);
            wcscpy_s(g_nid.szInfo, file.c_str());
            wcscpy_s(g_nid.szInfoTitle, T(L"Файл сохранён", L"File saved"));
            g_nid.dwInfoFlags = NIIF_INFO;
            Shell_NotifyIconW(NIM_MODIFY, &g_nid);
            g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
            savedNotified = true;
        }
        if (g_set.jpeg && saved) {
            HBITMAP fromFile = LoadHBitmapFromFile(path);
            CopyToClipboard(fromFile ? fromFile : hbmp);
            if (fromFile) DeleteObject(fromFile);
        } else {
            CopyToClipboard(hbmp);
        }
    }
    if (!savedNotified) NotifyCopied();
}

static RECT VirtualScreenRect() {
    return { GetSystemMetrics(SM_XVIRTUALSCREEN),
             GetSystemMetrics(SM_YVIRTUALSCREEN),
             GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
             GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) };
}

static void CaptureFullscreen() {
    FreezeCursorAtHotkey();
    if (g_hwndOverlay) { DestroyWindow(g_hwndOverlay); g_hwndOverlay = nullptr; }
    Sleep(80);
    RECT rc = VirtualScreenRect();
    HBITMAP hbmp = CaptureScreen(rc);
    if (hbmp) {
        SaveAndNotify(hbmp, rc);
        DeleteObject(hbmp);
    }
}



enum Tool { TOOL_NONE, TOOL_PEN, TOOL_LINE, TOOL_ARROW, TOOL_RECT, TOOL_CROSS, TOOL_TEXT, TOOL_BLUR };

struct Shape {
    Tool tool = TOOL_NONE;
    POINT a{}, b{};
    std::vector<POINT> pts;
    COLORREF color = RGB(255, 0, 0);
    int thickness = 3;
    double rot = 0;
    std::wstring text;
};

struct OverlayState {
    HBITMAP screen = nullptr;
    HBITMAP dimmed = nullptr;
    HBITMAP back = nullptr;
    RECT full = {};
    POINT start = {};
    POINT cur = {};
    bool dragging = false;
    bool active = false;

    
    bool annotating = false;
    RECT sel = {};              
    Tool tool = TOOL_PEN;
    COLORREF color = RGB(255, 0, 0);
    std::vector<Shape> shapes;
    Shape live;                 
    bool drawingShape = false;

    
    int  resizeHandle = -1;     
    bool movingSel = false;
    RECT selOrig = {};
    POINT moveAnchor{};

    
    int  selShape = -1;
    bool movingShape = false;
    bool rotatingShape = false;
    POINT lastPt{};

    int strokeW = 3;
    DWORD sizeHudUntil = 0;


    RECT tbVert[8];
    RECT tbBottom[4];
    int hoverBtn = -1;
};
static OverlayState g_ov;


enum {
    BTN_PEN = 0, BTN_LINE, BTN_ARROW, BTN_RECT, BTN_CROSS, BTN_TEXT, BTN_BLUR, BTN_COLOR,
    BTN_COPY = 100, BTN_SAVE, BTN_FULL, BTN_CLOSE
};

static HWND g_hwndTextEdit = nullptr;
static POINT g_textOrigin{};

static int TextFontPx(int thickness) {
    return max(14, thickness * 4 + 8);
}

static std::wstring GetWndTextW(HWND h) {
    if (!h) return {};
    int n = GetWindowTextLengthW(h);
    if (n <= 0) return {};
    std::wstring s(n, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    return s;
}

static SIZE MeasureMultilineText(const std::wstring& text, int fsz) {
    SIZE sz = { 80, fsz + 10 };
    if (text.empty()) return sz;
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT f = CreateFontW(fsz, 0, 0, 0, FW_BOLD, 0, 0, 0,
                          DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HGDIOBJ of = SelectObject(dc, f);
    RECT r = { 0, 0, 8000, 8000 };
    DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_NOPREFIX | DT_EDITCONTROL);
    sz.cx = max(80, r.right - r.left + 18);
    sz.cy = max(fsz + 10, r.bottom - r.top + 6);
    SelectObject(dc, of);
    DeleteObject(f);
    DeleteDC(dc);
    return sz;
}

static void ResizeTextEdit(HWND edit) {
    if (!edit) return;
    int fsz = TextFontPx(g_ov.strokeW);
    std::wstring t = GetWndTextW(edit);
    SIZE sz = MeasureMultilineText(t, fsz);
    RECT cur = {};
    GetWindowRect(edit, &cur);
    int cw = cur.right - cur.left, ch = cur.bottom - cur.top;
    if (sz.cx < cw) sz.cx = cw;
    if (sz.cy < ch) sz.cy = ch;
    if (sz.cx == cw && sz.cy == ch) return;
    SetWindowPos(edit, nullptr, 0, 0, sz.cx, sz.cy,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void CommitTextEdit(HWND overlay) {
    if (!g_hwndTextEdit) return;
    std::wstring text = GetWndTextW(g_hwndTextEdit);
    DestroyWindow(g_hwndTextEdit);
    g_hwndTextEdit = nullptr;
    if (!text.empty()) {
        Shape s;
        s.tool = TOOL_TEXT;
        s.a = g_textOrigin;
        int fsz = TextFontPx(g_ov.strokeW);
        SIZE sz = MeasureMultilineText(text, fsz);
        s.b = { g_textOrigin.x + sz.cx, g_textOrigin.y + sz.cy };
        s.text = std::move(text);
        s.color = g_ov.color;
        s.thickness = g_ov.strokeW;
        g_ov.shapes.push_back(s);
        g_ov.selShape = (int)g_ov.shapes.size() - 1;
    }
    if (overlay) InvalidateRect(overlay, nullptr, FALSE);
}

static LRESULT CALLBACK TextEditSubclass(HWND h, UINT m, WPARAM w, LPARAM l,
                                         UINT_PTR id, DWORD_PTR ref) {
    if (m == WM_MOUSEWHEEL) {
        SendMessageW(GetParent(h), m, w, l);
        return 0;
    }
    if (m == WM_KEYDOWN && w == VK_RETURN && (GetKeyState(VK_SHIFT) & 0x8000)) {
        SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)L"\n");
        return 0;
    }
    if (m == WM_KEYDOWN && w == VK_RETURN && !(GetKeyState(VK_SHIFT) & 0x8000)) {
        CommitTextEdit(GetParent(h));
        return 0;
    }
    if (m == WM_KEYDOWN && w == VK_ESCAPE) {
        DestroyWindow(h);
        g_hwndTextEdit = nullptr;
        if (GetParent(h)) InvalidateRect(GetParent(h), nullptr, FALSE);
        return 0;
    }
    if (m == WM_NCDESTROY) {
        HFONT f = (HFONT)SendMessageW(h, WM_GETFONT, 0, 0);
        RemoveWindowSubclass(h, TextEditSubclass, 1);
        if (f) DeleteObject(f);
    }
    return DefSubclassProc(h, m, w, l);
}

static void BeginTextEdit(HWND overlay, POINT p) {
    if (g_hwndTextEdit) CommitTextEdit(overlay);
    g_textOrigin = p;
    int fsz = TextFontPx(g_ov.strokeW);
    g_hwndTextEdit = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
        p.x, p.y - 2, 280, fsz + 10, overlay, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!g_hwndTextEdit) return;
    HFONT f = CreateFontW(fsz, 0, 0, 0, FW_BOLD, 0, 0, 0,
                          DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    SendMessageW(g_hwndTextEdit, WM_SETFONT, (WPARAM)f, TRUE);
    SendMessageW(g_hwndTextEdit, EM_SETTEXTCOLOR, (WPARAM)g_ov.color, 0);
    SendMessageW(g_hwndTextEdit, EM_SETBKCOLOR, 0, RGB(32, 32, 36));
    SetWindowSubclass(g_hwndTextEdit, TextEditSubclass, 1, 0);
    SetFocus(g_hwndTextEdit);
}

static RECT NormalizeRect(POINT a, POINT b) {
    RECT r = { min(a.x, b.x), min(a.y, b.y), max(a.x, b.x), max(a.y, b.y) };
    return r;
}

static bool GetSelRect(RECT* out) {
    if (g_ov.annotating) {
        *out = g_ov.sel;
        return true;
    }
    if (g_ov.dragging || (g_ov.cur.x != g_ov.start.x || g_ov.cur.y != g_ov.start.y)) {
        RECT s = NormalizeRect(g_ov.start, g_ov.cur);
        if (s.right - s.left > 3 && s.bottom - s.top > 3) {
            *out = s;
            return true;
        }
    }
    return false;
}


static std::wstring ScreenshotsDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetTempPathW(MAX_PATH, buf);
    if (n == 0 || n >= MAX_PATH)
        wcscpy_s(buf, L"C:\\Windows\\Temp\\");
    std::wstring dir = std::wstring(buf);
    if (!dir.empty() && dir.back() != L'\\')
        dir += L'\\';
    dir += L"lightslop";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

static void CleanupOldScreenshots() {
    std::wstring dir = ScreenshotsDir();
    int count = 0;
    WIN32_FIND_DATAW fd;
    const wchar_t* pats[] = { L"Screenshot_*.jpg", L"Screenshot_*.jpeg", L"Screenshot_*.png" };
    for (const wchar_t* pat : pats) {
        std::wstring pattern = dir + L"\\" + pat;
        HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                count++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (count < 5)
        return;
    for (const wchar_t* pat : pats) {
        std::wstring pattern = dir + L"\\" + pat;
        HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                std::wstring path = dir + L"\\" + fd.cFileName;
                DeleteFileW(path.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

static std::wstring NextScreenshotPath() {
    std::wstring dir = ScreenshotsDir();
    int maxN = 0;
    WIN32_FIND_DATAW fd;
    const wchar_t* ext = g_set.jpeg ? L"jpg" : L"png";
    std::wstring pattern = dir + L"\\Screenshot_*." + ext;
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        std::wstring prefix = L"Screenshot_";
        std::wstring suffix = std::wstring(L".") + ext;
        do {
            std::wstring fn = fd.cFileName;
            if (fn.size() <= prefix.size() + suffix.size()) continue;
            if (fn.compare(0, prefix.size(), prefix) != 0) continue;
            if (fn.compare(fn.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
            std::wstring num = fn.substr(prefix.size(), fn.size() - prefix.size() - suffix.size());
            if (num.empty() || num.find_first_not_of(L"0123456789") != std::wstring::npos) continue;
            int n = 0;
            for (wchar_t c : num) n = n * 10 + (c - L'0');
            if (n > maxN) maxN = n;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    wchar_t name[64];
    swprintf(name, 64, L"\\Screenshot_%d.%s", maxN + 1, ext);
    return dir + name;
}


static double DistPtSeg(POINT p, POINT a, POINT b) {
    double dx = (double)(b.x - a.x), dy = (double)(b.y - a.y);
    double len2 = dx * dx + dy * dy;
    if (len2 < 1e-9) {
        double ex = p.x - a.x, ey = p.y - a.y;
        return sqrt(ex * ex + ey * ey);
    }
    double t = ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2;
    if (t < 0) t = 0; if (t > 1) t = 1;
    double qx = a.x + t * dx, qy = a.y + t * dy;
    double ex = p.x - qx, ey = p.y - qy;
    return sqrt(ex * ex + ey * ey);
}

static POINT ShapeCenter(const Shape& s) {
    if (s.tool == TOOL_PEN && !s.pts.empty()) {
        long sx = 0, sy = 0;
        for (auto& p : s.pts) { sx += p.x; sy += p.y; }
        return { sx / (long)s.pts.size(), sy / (long)s.pts.size() };
    }
    return { (s.a.x + s.b.x) / 2, (s.a.y + s.b.y) / 2 };
}

static bool HitShapeAt(const Shape& s, POINT p, int tol) {
    
    POINT q = p;
    if ((s.tool == TOOL_RECT || s.tool == TOOL_CROSS) && s.rot != 0.0) {
        POINT c = ShapeCenter(s);
        double ca = cos(-s.rot), sa = sin(-s.rot);
        double x = p.x - c.x, y = p.y - c.y;
        q.x = c.x + (int)llround(x * ca - y * sa);
        q.y = c.y + (int)llround(x * sa + y * ca);
    }
    if (s.tool == TOOL_PEN) {
        if (s.pts.size() < 2) return false;
        for (size_t i = 1; i < s.pts.size(); i++)
            if (DistPtSeg(q, s.pts[i - 1], s.pts[i]) <= tol) return true;
        return false;
    }
    if (s.tool == TOOL_RECT || s.tool == TOOL_BLUR) {
        RECT r = { min(s.a.x, s.b.x), min(s.a.y, s.b.y), max(s.a.x, s.b.x), max(s.a.y, s.b.y) };
        RECT outer = r; InflateRect(&outer, tol, tol);
        if (!PtInRect(&outer, q)) return false;
        
        if (g_ov.tool == TOOL_NONE) return true;
        RECT inner = r; InflateRect(&inner, -tol, -tol);
        return !PtInRect(&inner, q);
    }
    
    if (s.tool == TOOL_TEXT) {
        RECT r = { min(s.a.x, s.b.x), min(s.a.y, s.b.y), max(s.a.x, s.b.x), max(s.a.y, s.b.y) };
        RECT outer = r; InflateRect(&outer, tol, tol);
        return PtInRect(&outer, q);
    }
    if (s.tool == TOOL_CROSS) {
        POINT c1 = s.a, c2 = { s.b.x, s.a.y }, c3 = s.b, c4 = { s.a.x, s.b.y };
        return DistPtSeg(q, c1, c3) <= tol || DistPtSeg(q, c2, c4) <= tol;
    }
    return DistPtSeg(q, s.a, s.b) <= tol;
}

static void TranslateShape(Shape& s, int dx, int dy) {
    s.a.x += dx; s.a.y += dy;
    s.b.x += dx; s.b.y += dy;
    for (auto& p : s.pts) { p.x += dx; p.y += dy; }
}

static void RotateShapePts(Shape& s, double ang, POINT piv) {
    
    if (s.tool == TOOL_RECT || s.tool == TOOL_CROSS) {
        s.rot += ang;
        return;
    }
    double ca = cos(ang), sa = sin(ang);
    auto rot = [&](POINT& p) {
        double x = p.x - piv.x, y = p.y - piv.y;
        p.x = piv.x + (int)llround(x * ca - y * sa);
        p.y = piv.y + (int)llround(x * sa + y * ca);
    };
    rot(s.a); rot(s.b);
    for (auto& p : s.pts) rot(p);
}


static void ShapeCorners(const Shape& s, POINT out[4]) {
    int x0 = min(s.a.x, s.b.x), y0 = min(s.a.y, s.b.y);
    int x1 = max(s.a.x, s.b.x), y1 = max(s.a.y, s.b.y);
    out[0] = { x0, y0 }; out[1] = { x1, y0 };
    out[2] = { x1, y1 }; out[3] = { x0, y1 };
    if (s.rot == 0.0) return;
    POINT c = { (x0 + x1) / 2, (y0 + y1) / 2 };
    double ca = cos(s.rot), sa = sin(s.rot);
    for (int i = 0; i < 4; i++) {
        double x = out[i].x - c.x, y = out[i].y - c.y;
        out[i].x = c.x + (int)llround(x * ca - y * sa);
        out[i].y = c.y + (int)llround(x * sa + y * ca);
    }
}


static RECT ShapeAABB(const Shape& s) {
    if (s.tool == TOOL_RECT || s.tool == TOOL_CROSS || s.tool == TOOL_TEXT || s.tool == TOOL_BLUR) {
        POINT c[4]; ShapeCorners(s, c);
        RECT r = { c[0].x, c[0].y, c[0].x, c[0].y };
        for (int i = 1; i < 4; i++) {
            r.left = min(r.left, c[i].x); r.top = min(r.top, c[i].y);
            r.right = max(r.right, c[i].x); r.bottom = max(r.bottom, c[i].y);
        }
        return r;
    }
    if (s.tool == TOOL_PEN && !s.pts.empty()) {
        RECT r = { s.pts[0].x, s.pts[0].y, s.pts[0].x, s.pts[0].y };
        for (auto& p : s.pts) {
            r.left = min(r.left, p.x); r.top = min(r.top, p.y);
            r.right = max(r.right, p.x); r.bottom = max(r.bottom, p.y);
        }
        return r;
    }
    return { min(s.a.x, s.b.x), min(s.a.y, s.b.y), max(s.a.x, s.b.x), max(s.a.y, s.b.y) };
}

static std::vector<POINT> SmoothPenPts(const std::vector<POINT>& in, int strength) {
    if (strength <= 0 || in.size() < 3) return in;
    std::vector<POINT> pts = in;
    int passes = 1 + (strength * 4) / 100;
    double alpha = 0.25 + 0.55 * (strength / 100.0);
    for (int pass = 0; pass < passes; pass++) {
        std::vector<POINT> out;
        out.reserve(pts.size());
        out.push_back(pts[0]);
        for (size_t i = 1; i + 1 < pts.size(); i++) {
            POINT p;
            p.x = (int)llround((1.0 - alpha) * pts[i].x + alpha * (pts[i - 1].x + pts[i + 1].x) * 0.5);
            p.y = (int)llround((1.0 - alpha) * pts[i].y + alpha * (pts[i - 1].y + pts[i + 1].y) * 0.5);
            out.push_back(p);
        }
        out.push_back(pts.back());
        pts.swap(out);
    }
    return pts;
}

static void StrokeShape(HDC dc, const Shape& s) {
    if (s.tool == TOOL_NONE) return;
    if (s.tool == TOOL_BLUR) return;
    if (s.tool == TOOL_TEXT && s.text.empty()) return;

    static ULONG_PTR gptok = 0;
    if (!gptok) {
        using namespace Gdiplus;
        GdiplusStartupInput gsi;
        if (GdiplusStartup(&gptok, &gsi, nullptr) != Ok) {
            gptok = 0;
            return;
        }
    }

    if (s.tool == TOOL_TEXT) {
        int fsz = TextFontPx(s.thickness);
        HFONT tf = CreateFontW(fsz, 0, 0, 0, FW_BOLD, 0, 0, 0,
                               DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HGDIOBJ of = SelectObject(dc, tf);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, s.color);
        SIZE ms = { 80, fsz + 10 };
        RECT mr = { 0, 0, 8000, 8000 };
        DrawTextW(dc, s.text.c_str(), -1, &mr, DT_CALCRECT | DT_NOPREFIX | DT_EDITCONTROL);
        ms.cx = max(80, mr.right - mr.left + 18);
        ms.cy = max(fsz + 10, mr.bottom - mr.top + 6);
        RECT tr = { s.a.x, s.a.y, s.a.x + ms.cx, s.a.y + ms.cy };
        DrawTextW(dc, s.text.c_str(), -1, &tr, DT_LEFT | DT_TOP | DT_NOPREFIX | DT_EDITCONTROL);
        SelectObject(dc, of);
        DeleteObject(tf);
        return;
    }

    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetCompositingQuality(CompositingQualityHighQuality);

    Color col(255, GetRValue(s.color), GetGValue(s.color), GetBValue(s.color));
    Pen pen(col, (REAL)s.thickness);
    pen.SetLineJoin(LineJoinRound);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);

    if (s.tool == TOOL_PEN && s.pts.size() >= 2) {
        std::vector<Point> pts(s.pts.size());
        for (size_t i = 0; i < s.pts.size(); i++)
            pts[i] = Point(s.pts[i].x, s.pts[i].y);
        g.DrawLines(&pen, pts.data(), (INT)pts.size());
    } else if (s.tool == TOOL_LINE) {
        g.DrawLine(&pen, s.a.x, s.a.y, s.b.x, s.b.y);
    } else if (s.tool == TOOL_ARROW) {
        double ang = atan2((double)(s.b.y - s.a.y), (double)(s.b.x - s.a.x));
        double hl = 12.0 + s.thickness * 2.0;
        double baseX = s.b.x - hl * cos(ang);
        double baseY = s.b.y - hl * sin(ang);

        Pen lpen(col, (REAL)s.thickness);
        lpen.SetLineJoin(LineJoinRound);
        lpen.SetStartCap(LineCapRound);
        lpen.SetEndCap(LineCapFlat);
        g.DrawLine(&lpen, (INT)s.a.x, (INT)s.a.y, (INT)baseX, (INT)baseY);

        double hw = 4.5 + s.thickness * 0.9;
        Point h1((INT)(baseX - hw * sin(ang)), (INT)(baseY + hw * cos(ang)));
        Point h2((INT)(baseX + hw * sin(ang)), (INT)(baseY - hw * cos(ang)));
        Point tip((INT)s.b.x, (INT)s.b.y);
        SolidBrush brush(col);
        Point head[3] = { tip, h1, h2 };
        g.FillPolygon(&brush, head, 3);
    } else if (s.tool == TOOL_RECT) {
        POINT c[4]; ShapeCorners(s, c);
        Point q[4] = { Point(c[0].x, c[0].y), Point(c[1].x, c[1].y),
                       Point(c[2].x, c[2].y), Point(c[3].x, c[3].y) };
        g.DrawPolygon(&pen, q, 4);
    } else if (s.tool == TOOL_CROSS) {
        POINT c[4]; ShapeCorners(s, c);
        g.DrawLine(&pen, c[0].x, c[0].y, c[2].x, c[2].y);
        g.DrawLine(&pen, c[1].x, c[1].y, c[3].x, c[3].y);
    }
}


static void DrawBlurRegion(HDC dc, HDC src, RECT br, int strength) {
    int bw = br.right - br.left, bh = br.bottom - br.top;
    if (bw < 2 || bh < 2) return;
    int f = strength + 8;
    if (f < 8) f = 8;
    int sw = bw / f, sh = bh / f;
    if (sw < 1) sw = 1;
    if (sh < 1) sh = 1;
    HDC sdc = CreateCompatibleDC(dc);
    HBITMAP sb = CreateCompatibleBitmap(dc, sw, sh);
    if (!sb) { DeleteDC(sdc); return; }
    HGDIOBJ ob = SelectObject(sdc, sb);
    SetStretchBltMode(sdc, HALFTONE);
    SetBrushOrgEx(sdc, 0, 0, nullptr);
    StretchBlt(sdc, 0, 0, sw, sh, src, br.left, br.top, bw, bh, SRCCOPY);
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    StretchBlt(dc, br.left, br.top, bw, bh, sdc, 0, 0, sw, sh, SRCCOPY);
    SelectObject(sdc, ob);
    DeleteObject(sb);
    DeleteDC(sdc);
}

static void DrawBtnIcon(HDC dc, RECT rc, int id, COLORREF col) {
    int cx = (rc.left + rc.right) / 2;
    int cy = (rc.top + rc.bottom) / 2;
    int w = rc.right - rc.left;
    int sw = (w >= 38) ? 2 : 2;
    HPEN pen = CreatePen(PS_SOLID, sw, col);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBr = SelectObject(dc, GetStockObject(NULL_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SetPolyFillMode(dc, ALTERNATE);

    switch (id) {
    case BTN_PEN: {
        
        auto X = [&](int vx) { return rc.left + vx; };
        auto Y = [&](int vy) { return rc.top + vy; };
        
        MoveToEx(dc, X(8), Y(26), nullptr);
        LineTo(dc, X(24), Y(10));   
        LineTo(dc, X(28), Y(14));   
        LineTo(dc, X(12), Y(30));   
        LineTo(dc, X(8), Y(26));    
        
        HBRUSH tipB = CreateSolidBrush(col);
        HGDIOBJ otip = SelectObject(dc, tipB);
        HPEN tipP = CreatePen(PS_SOLID, 1, col);
        HGDIOBJ otp = SelectObject(dc, tipP);
        POINT tip[3] = { {X(8),Y(26)}, {X(12),Y(30)}, {X(6),Y(32)} };
        Polygon(dc, tip, 3);
        SelectObject(dc, otp); DeleteObject(tipP);
        SelectObject(dc, otip); DeleteObject(tipB);
        
        MoveToEx(dc, X(21), Y(11), nullptr);
        LineTo(dc, X(25), Y(15));
        break;
    }
    case BTN_LINE:
        MoveToEx(dc, rc.left + 9, rc.bottom - 9, nullptr);
        LineTo(dc, rc.right - 9, rc.top + 9);
        break;
    case BTN_ARROW: {
        MoveToEx(dc, rc.left + 8, rc.bottom - 8, nullptr);
        LineTo(dc, rc.right - 9, rc.top + 9);
        MoveToEx(dc, rc.right - 9, rc.top + 9, nullptr); LineTo(dc, rc.right - 16, rc.top + 9);
        MoveToEx(dc, rc.right - 9, rc.top + 9, nullptr); LineTo(dc, rc.right - 9, rc.top + 16);
        break;
    }
    case BTN_RECT:
        
        Rectangle(dc, rc.left + 8, rc.top + 10, rc.right - 8, rc.bottom - 8);
        break;
    case BTN_CROSS:

        MoveToEx(dc, rc.left + 9, rc.top + 9, nullptr);
        LineTo(dc, rc.right - 9, rc.bottom - 9);
        MoveToEx(dc, rc.right - 9, rc.top + 9, nullptr);
        LineTo(dc, rc.left + 9, rc.bottom - 9);
        break;
    case BTN_TEXT: {
        int bw = rc.right - rc.left;
        int bh = rc.bottom - rc.top;
        int fh = bh - 6;
        HFONT tf = CreateFontW(fh, 0, 0, 0, FW_BOLD, 0, 0, 0,
                               DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HGDIOBJ of = SelectObject(dc, tf);
        SetTextColor(dc, col);
        RECT tr = rc;
        DrawTextW(dc, L"T", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
        DeleteObject(tf);
        (void)bw;
        break;
    }
    case BTN_BLUR: {
        int m = 8;
        for (int yy = 0; yy < 3; yy++) {
            for (int xx = 0; xx < 3; xx++) {
                int rad = 2 + ((xx + yy) % 2);
                int px = rc.left + m + xx * 7;
                int py = rc.top + m + yy * 7;
                HBRUSH hb = CreateSolidBrush(col);
                HGDIOBJ ohb = SelectObject(dc, hb);
                HGDIOBJ ohn = SelectObject(dc, GetStockObject(NULL_PEN));
                Ellipse(dc, px - rad, py - rad, px + rad, py + rad);
                SelectObject(dc, ohn);
                SelectObject(dc, ohb);
                DeleteObject(hb);
            }
        }
        break;
    }
    case BTN_COLOR: {
        
        int m = 7;
        RECT sw = { rc.left + m, rc.top + m, rc.right - m, rc.bottom - m };
        HBRUSH br = CreateSolidBrush(g_ov.color);
        HGDIOBJ ob = SelectObject(dc, br);
        HPEN pn2 = CreatePen(PS_SOLID, 1, RGB(227, 227, 232));
        HGDIOBJ op2 = SelectObject(dc, pn2);
        RoundRect(dc, sw.left, sw.top, sw.right, sw.bottom, 4, 4);
        SelectObject(dc, op2); DeleteObject(pn2);
        SelectObject(dc, ob); DeleteObject(br);
        break;
    }
    case BTN_COPY: {
        
        Rectangle(dc, rc.left + 8, rc.top + 8, rc.right - 12, rc.bottom - 12);
        MoveToEx(dc, rc.left + 13, rc.bottom - 12, nullptr);
        LineTo(dc, rc.left + 13, rc.bottom - 8);
        LineTo(dc, rc.right - 8, rc.bottom - 8);
        LineTo(dc, rc.right - 8, rc.top + 13);
        LineTo(dc, rc.right - 12, rc.top + 13);
        break;
    }
    case BTN_SAVE: {
        
        MoveToEx(dc, cx, rc.top + 9, nullptr); LineTo(dc, cx, rc.bottom - 13);
        MoveToEx(dc, cx - 5, rc.bottom - 18, nullptr); LineTo(dc, cx, rc.bottom - 13);
        LineTo(dc, cx + 5, rc.bottom - 18);
        MoveToEx(dc, rc.left + 9, rc.bottom - 8, nullptr); LineTo(dc, rc.right - 9, rc.bottom - 8);
        break;
    }
    case BTN_FULL: {
        
        MoveToEx(dc, rc.left + 9, rc.top + 15, nullptr); LineTo(dc, rc.left + 9, rc.top + 9); LineTo(dc, rc.left + 15, rc.top + 9);
        MoveToEx(dc, rc.right - 15, rc.top + 9, nullptr); LineTo(dc, rc.right - 9, rc.top + 9); LineTo(dc, rc.right - 9, rc.top + 15);
        MoveToEx(dc, rc.left + 9, rc.bottom - 15, nullptr); LineTo(dc, rc.left + 9, rc.bottom - 9); LineTo(dc, rc.left + 15, rc.bottom - 9);
        MoveToEx(dc, rc.right - 15, rc.bottom - 9, nullptr); LineTo(dc, rc.right - 9, rc.bottom - 9); LineTo(dc, rc.right - 9, rc.bottom - 15);
        break;
    }
    case BTN_CLOSE:
        MoveToEx(dc, rc.left + 10, rc.top + 10, nullptr); LineTo(dc, rc.right - 10, rc.bottom - 10);
        MoveToEx(dc, rc.right - 10, rc.top + 10, nullptr); LineTo(dc, rc.left + 10, rc.bottom - 10);
        break;
    }

    SelectObject(dc, oldBr);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}


static const wchar_t* BtnTip(int id) {
    switch (id) {
    case BTN_PEN:   return T(L"Ручка — свободный рисунок", L"Pen — freehand draw");
    case BTN_LINE:  return T(L"Линия", L"Line");
    case BTN_ARROW: return T(L"Стрелка", L"Arrow");
    case BTN_RECT:  return T(L"Прямоугольник", L"Rectangle");
    case BTN_CROSS: return T(L"Крестик", L"Cross");
    case BTN_TEXT:  return T(L"Текст", L"Text");
    case BTN_BLUR:  return T(L"Блюр — размыть участок", L"Blur — blur a region");
    case BTN_COLOR: return T(L"Цвет — нажми, чтобы сменить", L"Color — click to change");
    case BTN_COPY:  return T(L"Копировать (Ctrl+C / Enter)", L"Copy (Ctrl+C / Enter)");
    case BTN_SAVE:  return T(L"Сохранить с диалогом (Ctrl+S)", L"Save with dialog (Ctrl+S)");
    case BTN_FULL:  return T(L"Во весь экран", L"Full screen");
    case BTN_CLOSE: return T(L"Закрыть (Esc)", L"Close (Esc)");
    }
    return L"";
}

static void PaintBtn(HDC dc, RECT rc, int id, bool hover, bool active) {
    
    COLORREF bg;
    if (active)      bg = RGB(0x67, 0x50, 0xA4); 
    else if (hover)  bg = RGB(0x36, 0x36, 0x40); 
    else             bg = RGB(0x2A, 0x2A, 0x32); 
    COLORREF fg = active ? RGB(255, 255, 255) : RGB(0xE3, 0xE3, 0xE8);
    HBRUSH br = CreateSolidBrush(bg);
    HPEN pen = CreatePen(PS_SOLID, 1, bg); 
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, 10, 10); 
    SelectObject(dc, op); DeleteObject(pen);
    SelectObject(dc, ob); DeleteObject(br);
    DrawBtnIcon(dc, rc, id, fg);
}

static void LayoutToolbars(const RECT& sel, const RECT& client) {
    const int V = 36, VG = 4, H = 36, HG = 4;
    const int pad = 4, gap = 8;
    const int vertH = 8 * V + 7 * VG;
    const int nB = 4;
    const int totalW = nB * H + (nB - 1) * HG;

    int vx = sel.right + gap;
    if (vx + V > client.right - pad) {
        vx = sel.left - V - gap;
        if (vx < pad) {
            vx = sel.right - V - gap;
            if (vx < sel.left + gap) vx = sel.left + gap;
            if (vx + V > client.right - pad) vx = client.right - pad - V;
            if (vx < pad) vx = pad;
        }
    }
    int vy = sel.top;
    if (vy + vertH > client.bottom - pad) vy = client.bottom - pad - vertH;
    if (vy < pad) vy = pad;
    for (int i = 0; i < 8; i++) {
        int y = vy + i * (V + VG);
        g_ov.tbVert[i] = { vx, y, vx + V, y + V };
    }

    int by = sel.bottom + gap;
    if (by + H > client.bottom - pad) {
        by = sel.top - H - gap;
        if (by < pad) {
            by = sel.bottom - H - gap;
            if (by < sel.top + gap) by = sel.top + gap;
            if (by + H > client.bottom - pad) by = client.bottom - pad - H;
            if (by < pad) by = pad;
        }
    }
    int bx = sel.right - totalW;
    if (bx < pad) bx = pad;
    if (bx + totalW > client.right - pad) bx = client.right - pad - totalW;
    for (int i = 0; i < nB; i++) {
        int x = bx + i * (H + HG);
        g_ov.tbBottom[i] = { x, by, x + H, by + H };
    }
}

static int HitToolbar(POINT p) {
    for (int i = 0; i < 8; i++)
        if (PtInRect(&g_ov.tbVert[i], p)) return BTN_PEN + i;
    for (int i = 0; i < 4; i++)
        if (PtInRect(&g_ov.tbBottom[i], p)) return BTN_COPY + i;
    return -1;
}


static const POINT kHandleOff[8] = {
    {-1,-1},{0,-1},{1,-1},{1,0},{1,1},{0,1},{-1,1},{-1,0}
};
static POINT HandlePos(const RECT& r, int i) {
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    POINT p = { cx, cy };
    if (kHandleOff[i].x < 0) p.x = r.left;
    else if (kHandleOff[i].x > 0) p.x = r.right;
    if (kHandleOff[i].y < 0) p.y = r.top;
    else if (kHandleOff[i].y > 0) p.y = r.bottom;
    return p;
}
static int HitResizeHandle(POINT p) {
    for (int i = 0; i < 8; i++) {
        POINT h = HandlePos(g_ov.sel, i);
        if (abs(p.x - h.x) <= 9 && abs(p.y - h.y) <= 9) return i;
    }
    return -1;
}

static int HitShape(POINT p) {
    for (int i = (int)g_ov.shapes.size() - 1; i >= 0; i--) {
        int tol = (i == g_ov.selShape) ? 12 : 10;
        if (HitShapeAt(g_ov.shapes[i], p, tol)) return i;
        
        if (i == g_ov.selShape) {
            RECT b = ShapeAABB(g_ov.shapes[i]);
            InflateRect(&b, 6, 6);
            if (PtInRect(&b, p)) return i;
        }
    }
    return -1;
}

static void ApplyResizeHandle(int h, POINT p) {
    RECT r = g_ov.selOrig;
    const int MIN = 24;
    switch (h) {
    case 0: r.left = min(p.x, r.right - MIN); r.top = min(p.y, r.bottom - MIN); break;
    case 1: r.top = min(p.y, r.bottom - MIN); break;
    case 2: r.right = max(p.x, r.left + MIN); r.top = min(p.y, r.bottom - MIN); break;
    case 3: r.right = max(p.x, r.left + MIN); break;
    case 4: r.right = max(p.x, r.left + MIN); r.bottom = max(p.y, r.top + MIN); break;
    case 5: r.bottom = max(p.y, r.top + MIN); break;
    case 6: r.left = min(p.x, r.right - MIN); r.bottom = max(p.y, r.top + MIN); break;
    case 7: r.left = min(p.x, r.right - MIN); break;
    }
    int W = g_ov.full.right - g_ov.full.left;
    int H = g_ov.full.bottom - g_ov.full.top;
    r.left = max(0, min(r.left, W - MIN));
    r.top = max(0, min(r.top, H - MIN));
    r.right = max(r.left + MIN, min(r.right, W));
    r.bottom = max(r.top + MIN, min(r.bottom, H));
    g_ov.sel = r;
}


static POINT RotateHandle(const Shape& s) {
    RECT b = ShapeAABB(s);
    POINT c = { (b.left + b.right) / 2, b.top };
    c.y -= 30;
    return c;
}
static HWND g_hwndPal = nullptr;
static const COLORREF kPal[] = {
    RGB(255,0,0),   RGB(255,128,0), RGB(255,255,0), RGB(0,200,0),
    RGB(0,174,255), RGB(0,80,255),  RGB(160,0,255), RGB(255,0,255),
    RGB(255,255,255),RGB(192,192,192),RGB(128,128,128),RGB(0,0,0),
    RGB(255,105,180),RGB(0,255,255), RGB(139,90,43), RGB(255,80,80)
};
static const int kPalN = sizeof(kPal) / sizeof(kPal[0]);
static const int kPalCell = 28, kPalCols = 4, kPalPad = 6;

static LRESULT CALLBACK PaletteProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(RGB(32, 32, 38));
        FillRect(dc, &rc, bg); DeleteObject(bg);
        HPEN brd = CreatePen(PS_SOLID, 1, RGB(70, 70, 80));
        HGDIOBJ ob = SelectObject(dc, brd);
        HGDIOBJ obr = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, 0, 0, rc.right, rc.bottom);
        SelectObject(dc, obr); DeleteObject(brd);
        for (int i = 0; i < kPalN; i++) {
            int c = i % kPalCols, r = i / kPalCols;
            int x = kPalPad + c * (kPalCell + 4);
            int y = kPalPad + r * (kPalCell + 4);
            HBRUSH b = CreateSolidBrush(kPal[i]);
            HPEN p = CreatePen(PS_SOLID, 1,
                kPal[i] == g_ov.color ? RGB(0, 174, 255) : RGB(60, 60, 70));
            HGDIOBJ ob2 = SelectObject(dc, b);
            HGDIOBJ op2 = SelectObject(dc, p);
            Rectangle(dc, x, y, x + kPalCell, y + kPalCell);
            SelectObject(dc, op2); DeleteObject(p);
            SelectObject(dc, ob2); DeleteObject(b);
            if (kPal[i] == g_ov.color) {
                HPEN ck = CreatePen(PS_SOLID, 2, RGB(0, 174, 255));
                HGDIOBJ ok = SelectObject(dc, ck);
                MoveToEx(dc, x + 6, y + kPalCell / 2, nullptr);
                LineTo(dc, x + kPalCell / 2 - 1, y + kPalCell - 7);
                LineTo(dc, x + kPalCell - 5, y + 5);
                SelectObject(dc, ok); DeleteObject(ck);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT p = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        int c = (p.x - kPalPad) / (kPalCell + 4);
        int r = (p.y - kPalPad) / (kPalCell + 4);
        if (p.x >= kPalPad && p.y >= kPalPad &&
            c >= 0 && c < kPalCols && r >= 0) {
            int i = r * kPalCols + c;
            int lx = p.x - kPalPad - c * (kPalCell + 4);
            int ly = p.y - kPalPad - r * (kPalCell + 4);
            if (i < kPalN && lx < kPalCell && ly < kPalCell) {
                g_ov.color = kPal[i];
                DestroyWindow(hwnd);
                if (g_hwndOverlay) InvalidateRect(g_hwndOverlay, nullptr, FALSE);
                return 0;
            }
        }
        DestroyWindow(hwnd);
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE)
            DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_hwndPal = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void ShowColorPalette(HWND owner, RECT btn) {
    if (g_hwndPal) { DestroyWindow(g_hwndPal); g_hwndPal = nullptr; }
    int rows = (kPalN + kPalCols - 1) / kPalCols;
    int w = kPalPad * 2 + kPalCols * kPalCell + (kPalCols - 1) * 4 + 2;
    int h = kPalPad * 2 + rows * kPalCell + (rows - 1) * 4 + 2;
    int x = btn.right + 6;
    int y = btn.top;
    
    RECT vs = VirtualScreenRect();
    if (x + w > vs.right - 4) x = btn.left - w - 6;
    if (y + h > vs.bottom - 4) y = vs.bottom - h - 4;
    if (y < vs.top + 4) y = vs.top + 4;
    g_hwndPal = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"LightSlopPalette", L"",
        WS_POPUP, x, y, w, h,
        owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (g_hwndPal) {
        ShowWindow(g_hwndPal, SW_SHOW);
        UpdateWindow(g_hwndPal);
        SetForegroundWindow(g_hwndPal);
    }
}

static void PaintOverlay(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    int W = rc.right - rc.left;
    int H = rc.bottom - rc.top;

    if (!g_ov.back) {
        g_ov.back = CreateDib32(W, H);
    }
    HDC mem = CreateCompatibleDC(hdc);
    HGDIOBJ old = SelectObject(mem, g_ov.back);

    RECT sel = {};
    bool hasSel = GetSelRect(&sel);

    HDC src = CreateCompatibleDC(nullptr);
    HGDIOBJ so = SelectObject(src, hasSel ? g_ov.dimmed : g_ov.screen);
    BitBlt(mem, 0, 0, W, H, src, 0, 0, SRCCOPY);
    SelectObject(src, so);

    if (hasSel) {
        HGDIOBJ so2 = SelectObject(src, g_ov.screen);
        BitBlt(mem, sel.left, sel.top, sel.right - sel.left, sel.bottom - sel.top,
               src, sel.left, sel.top, SRCCOPY);
        SelectObject(src, so2);

        
        if (g_ov.annotating && (!g_ov.shapes.empty() || g_ov.drawingShape)) {
            SaveDC(mem);
            ExcludeClipRect(mem, sel.left, sel.top, sel.right, sel.bottom);
            
            RestoreDC(mem, -1);
            SaveDC(mem);
            IntersectClipRect(mem, sel.left + 1, sel.top + 1, sel.right - 1, sel.bottom - 1);
            for (auto& s : g_ov.shapes) {
                if (s.tool == TOOL_BLUR) {
                    HDC bdc = CreateCompatibleDC(mem);
                    HGDIOBJ obo = SelectObject(bdc, g_ov.screen);
                    DrawBlurRegion(mem, bdc, ShapeAABB(s), s.thickness);
                    SelectObject(bdc, obo);
                    DeleteDC(bdc);
                }
            }
            if (g_ov.drawingShape && g_ov.live.tool == TOOL_BLUR) {
                HDC bdc = CreateCompatibleDC(mem);
                HGDIOBJ obo = SelectObject(bdc, g_ov.screen);
                DrawBlurRegion(mem, bdc, ShapeAABB(g_ov.live), g_ov.live.thickness);
                SelectObject(bdc, obo);
                DeleteDC(bdc);
            }
            for (auto& s : g_ov.shapes) if (s.tool != TOOL_BLUR) StrokeShape(mem, s);
            if (g_ov.drawingShape && g_ov.live.tool != TOOL_BLUR) StrokeShape(mem, g_ov.live);
            if (g_hwndTextEdit) {
                std::wstring tbuf = GetWndTextW(g_hwndTextEdit);
                if (!tbuf.empty()) {
                    Shape prev;
                    prev.tool = TOOL_TEXT;
                    prev.a = g_textOrigin;
                    prev.text = std::move(tbuf);
                    prev.color = g_ov.color;
                    prev.thickness = g_ov.strokeW;
                    int fsz = TextFontPx(g_ov.strokeW);
                    SIZE sz = MeasureMultilineText(prev.text, fsz);
                    prev.b = { g_textOrigin.x + sz.cx, g_textOrigin.y + sz.cy };
                    StrokeShape(mem, prev);
                }
            }
            RestoreDC(mem, -1);
        }

        
        HPEN pen = CreatePen(PS_SOLID, g_ov.annotating ? 4 : 1, RGB(0, 174, 255));
        HGDIOBJ oldPen = SelectObject(mem, pen);
        HGDIOBJ oldBr = SelectObject(mem, GetStockObject(NULL_BRUSH));
        Rectangle(mem, sel.left, sel.top, sel.right, sel.bottom);
        SelectObject(mem, oldBr);
        SelectObject(mem, oldPen);
        DeleteObject(pen);

        
        if (g_ov.annotating) {
            for (int i = 0; i < 8; i++) {
                POINT h = HandlePos(sel, i);
                RECT hr = { h.x - 5, h.y - 5, h.x + 5, h.y + 5 };
                HBRUSH hb = CreateSolidBrush(RGB(255, 255, 255));
                HPEN hp = CreatePen(PS_SOLID, 1, RGB(0, 174, 255));
                HGDIOBJ ohb = SelectObject(mem, hb);
                HGDIOBJ ohp = SelectObject(mem, hp);
                Rectangle(mem, hr.left, hr.top, hr.right, hr.bottom);
                SelectObject(mem, ohp); DeleteObject(hp);
                SelectObject(mem, ohb); DeleteObject(hb);
            }
        }

        
        if (g_ov.annotating && g_ov.selShape >= 0 && g_ov.selShape < (int)g_ov.shapes.size()) {
            const Shape& sh = g_ov.shapes[g_ov.selShape];
            HPEN sp = CreatePen(PS_DOT, 1, RGB(255, 255, 255));
            HGDIOBJ osp = SelectObject(mem, sp);
            HGDIOBJ obr = SelectObject(mem, GetStockObject(NULL_BRUSH));
            RECT b = ShapeAABB(sh);
            InflateRect(&b, 4, 4);
            Rectangle(mem, b.left, b.top, b.right, b.bottom);
            
            POINT rh = RotateHandle(sh);
            POINT topC = rh; topC.y += 30;
            MoveToEx(mem, topC.x, topC.y, nullptr);
            LineTo(mem, rh.x, rh.y);
            HBRUSH kb = CreateSolidBrush(RGB(0, 174, 255));
            HPEN kp = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
            HGDIOBJ okb = SelectObject(mem, kb);
            HGDIOBJ okp = SelectObject(mem, kp);
            Ellipse(mem, rh.x - 12, rh.y - 12, rh.x + 12, rh.y + 12);
            
            HPEN ap = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
            HGDIOBJ oap = SelectObject(mem, ap);
            Arc(mem, rh.x - 7, rh.y - 7, rh.x + 7, rh.y + 7, rh.x + 7, rh.y - 2, rh.x - 2, rh.y - 7);
            SelectObject(mem, oap); DeleteObject(ap);
            SelectObject(mem, okp); DeleteObject(kp);
            SelectObject(mem, okb); DeleteObject(kb);
            SelectObject(mem, obr);
            SelectObject(mem, osp); DeleteObject(sp);
        }

        
        int w = sel.right - sel.left, h = sel.bottom - sel.top;
        wchar_t txt[64];
        swprintf(txt, 64, L"%d x %d", w, h);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, RGB(255, 255, 255));
        HFONT font = CreateFontW(30, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HGDIOBJ oldFont = SelectObject(mem, font);
        RECT tr;
        int labelH = 38;
        if (sel.top >= labelH + 6)
            tr = { sel.left, sel.top - labelH - 4, sel.left + 320, sel.top - 4 };
        else
            tr = { sel.left, sel.bottom + 4, sel.left + 320, sel.bottom + 4 + labelH };
        DrawTextW(mem, txt, -1, &tr, DT_LEFT | DT_NOPREFIX | DT_SINGLELINE);
        SelectObject(mem, oldFont);
        DeleteObject(font);

        
        if (g_ov.annotating) {
            LayoutToolbars(sel, rc);
            for (int i = 0; i < 8; i++) {
                int id = BTN_PEN + i;
                bool activeTool = false;
                if (id <= BTN_BLUR)
                    activeTool = (g_ov.tool == (Tool)(id + 1));
                PaintBtn(mem, g_ov.tbVert[i], id, g_ov.hoverBtn == id, activeTool);
            }
            
            for (int i = 0; i < 4; i++) {
                int id = BTN_COPY + i;
                PaintBtn(mem, g_ov.tbBottom[i], id, g_ov.hoverBtn == id, false);
            }

            
            if (g_ov.hoverBtn >= 0) {
                const wchar_t* tip = BtnTip(g_ov.hoverBtn);
                if (tip && tip[0]) {
                    RECT br = {};
                    bool found = false;
                    if (g_ov.hoverBtn >= BTN_PEN && g_ov.hoverBtn <= BTN_COLOR) {
                        br = g_ov.tbVert[g_ov.hoverBtn - BTN_PEN];
                        found = true;
                    } else if (g_ov.hoverBtn >= BTN_COPY && g_ov.hoverBtn <= BTN_CLOSE) {
                        br = g_ov.tbBottom[g_ov.hoverBtn - BTN_COPY];
                        found = true;
                    }
                    if (found) {
                        HFONT tfont = CreateFontW(14, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                                                  DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
                        HGDIOBJ oldTf = SelectObject(mem, tfont);
                        RECT mr = {0, 0, 400, 40};
                        DrawTextW(mem, tip, -1, &mr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
                        int tw = mr.right - mr.left + 16;
                        int th = mr.bottom - mr.top + 10;
                        RECT tr;
                        bool isVert = (g_ov.hoverBtn >= BTN_PEN && g_ov.hoverBtn <= BTN_COLOR);
                        if (isVert) {
                            tr = { br.left - tw - 6, br.top, br.left - 6, br.top + th };
                            if (tr.left < 4) { tr.left = br.right + 6; tr.right = tr.left + tw; }
                        } else {
                            tr = { br.left, br.top - th - 6, br.left + tw, br.top - 6 };
                            if (tr.top < 4) { tr.top = br.bottom + 6; tr.bottom = tr.top + th; }
                        }
                        
                        if (tr.right > rc.right - 4) { tr.left -= (tr.right - (rc.right - 4)); tr.right = rc.right - 4; }
                        if (tr.bottom > rc.bottom - 4) { tr.top -= (tr.bottom - (rc.bottom - 4)); tr.bottom = rc.bottom - 4; }
                        HBRUSH tb = CreateSolidBrush(RGB(20, 20, 24));
                        HPEN tp = CreatePen(PS_SOLID, 1, RGB(70, 70, 80));
                        HGDIOBJ otb = SelectObject(mem, tb);
                        HGDIOBJ otp = SelectObject(mem, tp);
                        RoundRect(mem, tr.left, tr.top, tr.right, tr.bottom, 6, 6);
                        SelectObject(mem, otp); DeleteObject(tp);
                        SelectObject(mem, otb); DeleteObject(tb);
                        SetTextColor(mem, RGB(232, 234, 237));
                        RECT tt = tr;
                        InflateRect(&tt, -8, -5);
                        DrawTextW(mem, tip, -1, &tt, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                        SelectObject(mem, oldTf);
                        DeleteObject(tfont);
                    }
                }
            }
        }

        if (g_ov.annotating && GetTickCount() < g_ov.sizeHudUntil) {
            wchar_t buf[32];
            wsprintfW(buf, L"%d / 24", g_ov.strokeW);
            HFONT tfont = CreateFontW(16, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
                                      DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            HGDIOBJ oldTf = SelectObject(mem, tfont);
            RECT mr = { 0, 0, 200, 40 };
            DrawTextW(mem, buf, -1, &mr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            int tw = mr.right - mr.left + 28;
            int th = mr.bottom - mr.top + 14;
            int trl = W - 12 - tw;
            RECT tr = { trl, 12, trl + tw, 12 + th };
            HBRUSH tb = CreateSolidBrush(RGB(20, 20, 24));
            HPEN tp = CreatePen(PS_SOLID, 1, RGB(90, 90, 100));
            HGDIOBJ otb = SelectObject(mem, tb);
            HGDIOBJ otp = SelectObject(mem, tp);
            RoundRect(mem, tr.left, tr.top, tr.right, tr.bottom, 8, 8);
            SelectObject(mem, otp); DeleteObject(tp);
            SelectObject(mem, otb); DeleteObject(tb);

            int barMax = tw - 20;
            int barW = (int)((double)g_ov.strokeW / 24.0 * barMax);
            if (barW < 2) barW = 2;
            RECT barBg = { tr.left + 10, tr.bottom - 14, tr.left + 10 + barMax, tr.bottom - 8 };
            RECT barFg = { barBg.left, barBg.top, barBg.left + barW, barBg.bottom };
            HBRUSH bgb = CreateSolidBrush(RGB(50, 50, 56));
            HBRUSH fgb = CreateSolidBrush(g_ov.color);
            FillRect(mem, &barBg, bgb);
            FillRect(mem, &barFg, fgb);
            DeleteObject(bgb);
            DeleteObject(fgb);

            SetTextColor(mem, RGB(232, 234, 237));
            SetBkMode(mem, TRANSPARENT);
            RECT tt = { tr.left + 10, tr.top + 4, tr.right - 10, tr.bottom - 14 };
            DrawTextW(mem, buf, -1, &tt, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(mem, oldTf);
            DeleteObject(tfont);
        }
    }
    SelectObject(src, so);
    DeleteDC(src);

    BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}


static void FinishCapture(HWND hwnd, bool toFile, bool askPath = false) {
    if (g_hwndTextEdit) CommitTextEdit(hwnd);
    RECT sel = g_ov.sel;
    if (sel.right - sel.left < 4 || sel.bottom - sel.top < 4) {
        DestroyWindow(hwnd);
        return;
    }
    RECT selClient = sel;
    RECT selScreen = sel;
    OffsetRect(&selScreen, g_ov.full.left, g_ov.full.top);
    if (g_set.rememberRect) { g_set.lastRect = selScreen; SaveSettings(); }
    HBITMAP hbmp = CropBitmap(g_ov.screen, selClient);
    if (!hbmp) { DestroyWindow(hwnd); return; }

    if (!g_ov.shapes.empty()) {
        int cw = sel.right - sel.left, ch = sel.bottom - sel.top;
        bool hasBlur = false;
        for (auto& s : g_ov.shapes) if (s.tool == TOOL_BLUR) { hasBlur = true; break; }
        if (hasBlur) {
            HBITMAP srcCopy = nullptr;
            {
                HDC cdc = CreateCompatibleDC(nullptr);
                HGDIOBJ oc = SelectObject(cdc, hbmp);
                srcCopy = CreateCompatibleBitmap(cdc, cw, ch);
                if (srcCopy) {
                    HDC ddc = CreateCompatibleDC(cdc);
                    HGDIOBJ od = SelectObject(ddc, srcCopy);
                    BitBlt(ddc, 0, 0, cw, ch, cdc, 0, 0, SRCCOPY);
                    SelectObject(ddc, od);
                    DeleteDC(ddc);
                }
                SelectObject(cdc, oc);
                DeleteDC(cdc);
            }
            if (srcCopy) {
                HDC dcDst = CreateCompatibleDC(nullptr);
                HGDIOBJ od = SelectObject(dcDst, hbmp);
                HDC dcSrc = CreateCompatibleDC(nullptr);
                HGDIOBJ os = SelectObject(dcSrc, srcCopy);
                for (auto& s : g_ov.shapes) {
                    if (s.tool != TOOL_BLUR) continue;
                    RECT br = ShapeAABB(s);
                    OffsetRect(&br, -sel.left, -sel.top);
                    DrawBlurRegion(dcDst, dcSrc, br, s.thickness);
                }
                SelectObject(dcSrc, os);
                DeleteDC(dcSrc);
                SelectObject(dcDst, od);
                DeleteDC(dcDst);
                DeleteObject(srcCopy);
            }
        }
        HDC dc = CreateCompatibleDC(nullptr);
        HGDIOBJ old = SelectObject(dc, hbmp);
        SaveDC(dc);
        int w = sel.right - sel.left, h = sel.bottom - sel.top;
        IntersectClipRect(dc, 0, 0, w, h);
        for (auto& s : g_ov.shapes) {
            Shape t = s;
            t.a.x -= sel.left; t.a.y -= sel.top;
            t.b.x -= sel.left; t.b.y -= sel.top;
            for (auto& p : t.pts) { p.x -= sel.left; p.y -= sel.top; }
            StrokeShape(dc, t);
        }
        RestoreDC(dc, -1);
        SelectObject(dc, old);
        DeleteDC(dc);
    }

    DrawCursorOn(hbmp, selScreen);

    if (toFile) {
        std::wstring path = NextScreenshotPath();
        bool saved = false;
        if (askPath) {
            wchar_t file[MAX_PATH] = {};
            wcscpy_s(file, path.substr(path.find_last_of(L'\\') + 1).c_str());
            OPENFILENAMEW ofn = { sizeof(ofn) };
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = g_set.jpeg
                ? (g_set.lang ? L"JPEG\0*.jpg\0All\0*.*\0" : L"JPEG\0*.jpg\0Все\0*.*\0")
                : (g_set.lang ? L"PNG\0*.png\0All\0*.*\0" : L"PNG\0*.png\0Все\0*.*\0");
            ofn.lpstrFile = file;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrDefExt = g_set.jpeg ? L"jpg" : L"png";
            ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
            if (!GetSaveFileNameW(&ofn)) {
                DeleteObject(hbmp);
                return;
            }
            path = file;
            saved = SaveHBitmap(hbmp, path, g_set.jpeg, g_set.jpegQuality);
        } else {
            saved = SaveHBitmap(hbmp, path, g_set.jpeg, g_set.jpegQuality);
        }
        if (saved && g_set.notify) {
            g_nid.uFlags = NIF_INFO;
            std::wstring file = path.substr(path.find_last_of(L'\\') + 1);
            wcscpy_s(g_nid.szInfo, file.c_str());
            wcscpy_s(g_nid.szInfoTitle, T(L"Файл сохранён", L"File saved"));
            g_nid.dwInfoFlags = NIIF_INFO;
            Shell_NotifyIconW(NIM_MODIFY, &g_nid);
            g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
            MessageBeep(MB_ICONINFORMATION);
        }
    } else {
        if (g_set.jpeg) {
            std::wstring path = NextScreenshotPath();
            HBITMAP fromFile = nullptr;
            if (SaveHBitmap(hbmp, path, true, g_set.jpegQuality))
                fromFile = LoadHBitmapFromFile(path);
            CopyToClipboard(fromFile ? fromFile : hbmp);
            if (fromFile) DeleteObject(fromFile);
        } else {
            CopyToClipboard(hbmp);
        }
        NotifyCopied();
    }
    DeleteObject(hbmp);
    DestroyWindow(hwnd);
}

static LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_PAINT:
        PaintOverlay(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wParam;
        SetTextColor(dc, g_ov.color);
        SetBkColor(dc, RGB(32, 32, 36));
        static HBRUSH tb = nullptr;
        if (!tb) tb = CreateSolidBrush(RGB(32, 32, 36));
        return (LRESULT)tb;
    }
    case WM_COMMAND:
        if (g_hwndTextEdit && (HWND)lParam == g_hwndTextEdit &&
            HIWORD(wParam) == EN_CHANGE) {
            ResizeTextEdit(g_hwndTextEdit);
            return 0;
        }
        break;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr,
            (g_ov.annotating && g_ov.tool != TOOL_NONE) ? IDC_CROSS : IDC_ARROW));
        return TRUE;
    case WM_LBUTTONDOWN: {
        POINT p = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        SetCapture(hwnd);

        if (g_ov.annotating) {
            
            if (g_ov.selShape >= 0 && g_ov.selShape < (int)g_ov.shapes.size()) {
                POINT rh = RotateHandle(g_ov.shapes[g_ov.selShape]);
                if (abs(p.x - rh.x) <= 16 && abs(p.y - rh.y) <= 16) {
                    g_ov.rotatingShape = true;
                    g_ov.resizeHandle = -1;
                    g_ov.movingSel = false;
                    g_ov.movingShape = false;
                    g_ov.drawingShape = false;
                    g_ov.lastPt = p;
                    return 0;
                }
            }
            
            int h = HitResizeHandle(p);
            if (h >= 0) {
                g_ov.resizeHandle = h;
                g_ov.selOrig = g_ov.sel;
                g_ov.movingSel = false;
                g_ov.rotatingShape = false;
                return 0;
            }
            
            int btn = HitToolbar(p);
            if (btn >= 0) {
                ReleaseCapture();
                if (g_hwndTextEdit) CommitTextEdit(hwnd);
                switch (btn) {
                case BTN_PEN: case BTN_LINE: case BTN_ARROW:
                case BTN_RECT: case BTN_CROSS: case BTN_TEXT: case BTN_BLUR: {
                    Tool t = (Tool)(btn + 1);
                    g_ov.tool = (g_ov.tool == t) ? TOOL_NONE : t;
                    g_ov.selShape = -1;
                    g_ov.drawingShape = false;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                case BTN_COLOR:
                    ShowColorPalette(hwnd, g_ov.tbVert[BTN_COLOR - BTN_PEN]);
                    return 0;
                case BTN_COPY:  FinishCapture(hwnd, false); return 0;
                case BTN_SAVE:  FinishCapture(hwnd, true, true); return 0;
                case BTN_FULL:
                    DestroyWindow(hwnd);
                    CaptureFullscreen();
                    return 0;
                case BTN_CLOSE:
                    DestroyWindow(hwnd);
                    return 0;
                }
                return 0;
            }
            
            int si = HitShape(p);
            if (si >= 0) {
                g_ov.selShape = si;
                g_ov.movingShape = true;
                g_ov.lastPt = p;
                g_ov.drawingShape = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            RECT s = g_ov.sel;
            bool inside = (p.x >= s.left && p.x < s.right && p.y >= s.top && p.y < s.bottom);

            if (inside && g_ov.tool == TOOL_TEXT) {
                BeginTextEdit(hwnd, p);
                return 0;
            }
            if (inside && g_ov.tool != TOOL_NONE) {
                if (g_hwndTextEdit) CommitTextEdit(hwnd);
                g_ov.selShape = -1;
                g_ov.drawingShape = true;
                g_ov.live = Shape{};
                g_ov.live.tool = g_ov.tool;
                g_ov.live.color = g_ov.color;
                g_ov.live.thickness = g_ov.strokeW;
                if (g_ov.tool == TOOL_PEN) {
                    g_ov.live.pts.push_back(p);
                } else {
                    g_ov.live.a = p;
                    g_ov.live.b = p;
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            if (g_hwndTextEdit) CommitTextEdit(hwnd);
            g_ov.selShape = -1;
            g_ov.drawingShape = false;
            g_ov.movingSel = true;
            g_ov.moveAnchor = p;
            g_ov.selOrig = g_ov.sel;
            g_ov.rotatingShape = false;
            g_ov.resizeHandle = -1;
            g_ov.movingShape = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        
        g_ov.start = p;
        g_ov.cur = p;
        g_ov.dragging = true;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (g_ov.annotating && (GetKeyState(VK_CONTROL) & 0x8000)) {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            int before = g_ov.strokeW;
            if (delta > 0) g_ov.strokeW = min(24, g_ov.strokeW + 1);
            else           g_ov.strokeW = max(1, g_ov.strokeW - 1);
            if (g_ov.strokeW != before) {
                g_ov.sizeHudUntil = GetTickCount() + 1400;
                if (g_hwndTextEdit) {
                    int fsz = TextFontPx(g_ov.strokeW);
                    HFONT oldF = (HFONT)SendMessageW(g_hwndTextEdit, WM_GETFONT, 0, 0);
                    HFONT f = CreateFontW(fsz, 0, 0, 0, FW_BOLD, 0, 0, 0,
                                          DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
                    SendMessageW(g_hwndTextEdit, WM_SETFONT, (WPARAM)f, TRUE);
                    if (oldF) DeleteObject(oldF);
                    ResizeTextEdit(g_hwndTextEdit);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };

        if (g_ov.annotating) {
            
            bool busy = g_ov.resizeHandle >= 0 || g_ov.movingSel ||
                        g_ov.rotatingShape || g_ov.movingShape || g_ov.drawingShape;
            if (!busy) {
                int btn = HitToolbar(p);
                if (btn != g_ov.hoverBtn) {
                    g_ov.hoverBtn = btn;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            if (g_ov.resizeHandle >= 0) {
                ApplyResizeHandle(g_ov.resizeHandle, p);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (g_ov.movingSel) {
                int dx = p.x - g_ov.moveAnchor.x;
                int dy = p.y - g_ov.moveAnchor.y;
                g_ov.sel = g_ov.selOrig;
                OffsetRect(&g_ov.sel, dx, dy);
                RECT cr;
                GetClientRect(hwnd, &cr);
                int w = g_ov.sel.right - g_ov.sel.left;
                int h = g_ov.sel.bottom - g_ov.sel.top;
                if (g_ov.sel.left < cr.left)   { g_ov.sel.left = cr.left;   g_ov.sel.right = cr.left + w; }
                if (g_ov.sel.top < cr.top)     { g_ov.sel.top = cr.top;     g_ov.sel.bottom = cr.top + h; }
                if (g_ov.sel.right > cr.right) { g_ov.sel.right = cr.right; g_ov.sel.left = cr.right - w; }
                if (g_ov.sel.bottom > cr.bottom){ g_ov.sel.bottom = cr.bottom; g_ov.sel.top = cr.bottom - h; }
                g_ov.start = { g_ov.sel.left, g_ov.sel.top };
                g_ov.cur   = { g_ov.sel.right, g_ov.sel.bottom };
                LayoutToolbars(g_ov.sel, cr);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (g_ov.rotatingShape && g_ov.selShape >= 0 && g_ov.selShape < (int)g_ov.shapes.size()) {
                Shape& sh = g_ov.shapes[g_ov.selShape];
                POINT piv = ShapeCenter(sh);
                double a0 = atan2((double)(g_ov.lastPt.y - piv.y), (double)(g_ov.lastPt.x - piv.x));
                double a1 = atan2((double)(p.y - piv.y), (double)(p.x - piv.x));
                double da = a1 - a0;
                const double kPi = 3.14159265358979323846;
                while (da > kPi) da -= 2 * kPi;
                while (da < -kPi) da += 2 * kPi;
                if (da != 0.0) {
                    RotateShapePts(sh, da, piv);
                    g_ov.lastPt = p;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (g_ov.movingShape && g_ov.selShape >= 0 && g_ov.selShape < (int)g_ov.shapes.size()) {
                int dx = p.x - g_ov.lastPt.x;
                int dy = p.y - g_ov.lastPt.y;
                if (dx || dy) {
                    TranslateShape(g_ov.shapes[g_ov.selShape], dx, dy);
                    g_ov.lastPt = p;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (g_ov.drawingShape) {
                if (g_ov.live.tool == TOOL_PEN) {
                    if (g_ov.live.pts.empty() ||
                        abs(g_ov.live.pts.back().x - p.x) + abs(g_ov.live.pts.back().y - p.y) > 2)
                        g_ov.live.pts.push_back(p);
                } else {
                    g_ov.live.b = p;
                }
                RECT u = g_ov.sel;
                InflateRect(&u, 32, 32);
                InvalidateRect(hwnd, &u, FALSE);
            }
            return 0;
        }

        if (g_ov.dragging) {
            RECT oldSel, newSel;
            bool hadOld = GetSelRect(&oldSel);
            g_ov.cur = p;
            bool hasNew = GetSelRect(&newSel);
            if (hadOld != hasNew) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (!hasNew) return 0;
            RECT u;
            UnionRect(&u, &oldSel, &newSel);
            InflateRect(&u, 8, 48);
            InvalidateRect(hwnd, &u, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        ReleaseCapture();
        POINT p = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };

        if (g_ov.annotating) {
            if (g_ov.resizeHandle >= 0) {
                g_ov.resizeHandle = -1;
                return 0;
            }
            if (g_ov.movingSel) {
                g_ov.movingSel = false;
                return 0;
            }
            if (g_ov.rotatingShape) {
                g_ov.rotatingShape = false;
                return 0;
            }
            if (g_ov.movingShape) {
                g_ov.movingShape = false;
                return 0;
            }
            if (g_ov.drawingShape) {
                g_ov.drawingShape = false;
                if (g_ov.live.tool == TOOL_PEN) {
                    if (g_ov.live.pts.size() >= 2) {
                        if (g_set.penSmooth > 0)
                            g_ov.live.pts = SmoothPenPts(g_ov.live.pts, g_set.penSmooth);
                        g_ov.shapes.push_back(g_ov.live);
                        g_ov.selShape = (int)g_ov.shapes.size() - 1;
                    }
                } else {
                    int dx = abs(g_ov.live.a.x - g_ov.live.b.x);
                    int dy = abs(g_ov.live.a.y - g_ov.live.b.y);
                    if (dx + dy > 6) {
                        g_ov.shapes.push_back(g_ov.live);
                        g_ov.selShape = (int)g_ov.shapes.size() - 1;
                    }
                }
                g_ov.live = Shape{};
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        if (g_ov.dragging) {
            g_ov.dragging = false;
            g_ov.cur = p;
            RECT sel = NormalizeRect(g_ov.start, g_ov.cur);
            if (sel.right - sel.left < 4 || sel.bottom - sel.top < 4) {
                DestroyWindow(hwnd);
                return 0;
            }
            
            g_ov.annotating = true;
            g_ov.sel = sel;
            g_ov.tool = TOOL_NONE; 
            g_ov.shapes.clear();
            g_ov.drawingShape = false;
            g_ov.hoverBtn = -1;
            g_ov.resizeHandle = -1;
            g_ov.movingSel = false;
            g_ov.selShape = -1;
            g_ov.movingShape = false;
            g_ov.rotatingShape = false;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

        if (wParam == VK_ESCAPE) {
            if (g_ov.annotating && g_ov.selShape >= 0 && !g_ov.drawingShape) {
                g_ov.selShape = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (g_ov.annotating && !g_ov.shapes.empty() && !g_ov.drawingShape) {
                g_ov.shapes.clear();
                g_ov.selShape = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        }

        if (g_ov.annotating) {
            if (wParam == 'A' && ctrl) {
                g_ov.start = {0, 0};
                g_ov.cur = { g_ov.full.right - g_ov.full.left - 1,
                             g_ov.full.bottom - g_ov.full.top - 1 };
                RECT r = NormalizeRect(g_ov.start, g_ov.cur);
                g_ov.sel = r;
                g_ov.selShape = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wParam == 'S' && ctrl) { FinishCapture(hwnd, true, true); return 0; }
            if (wParam == 'C' && ctrl && shift) { FinishCapture(hwnd, true); return 0; }
            if (wParam == 'C' && ctrl)          { FinishCapture(hwnd, false); return 0; }
            if (wParam == VK_RETURN)            { FinishCapture(hwnd, false); return 0; }
            if (wParam == VK_DELETE && g_ov.selShape >= 0) {
                g_ov.shapes.erase(g_ov.shapes.begin() + g_ov.selShape);
                g_ov.selShape = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wParam == 'Z' && ctrl) {
                if (!g_ov.shapes.empty()) {
                    g_ov.shapes.pop_back();
                    g_ov.selShape = -1;
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wParam >= '1' && wParam <= '5') {
                g_ov.tool = (Tool)(wParam - '1' + 1);
                g_ov.selShape = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return 0;
        }

        
        if (wParam == 'A' && ctrl) {
            g_ov.start = {0, 0};
            g_ov.cur = { g_ov.full.right - g_ov.full.left - 1,
                         g_ov.full.bottom - g_ov.full.top - 1 };
            g_ov.annotating = true;
            g_ov.sel = NormalizeRect(g_ov.start, g_ov.cur);
            g_ov.selShape = -1;
            g_ov.hoverBtn = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        if (wParam == 'C' && ctrl) {
            RECT sel = NormalizeRect(g_ov.start, g_ov.cur);
            if (sel.right - sel.left >= 4 && sel.bottom - sel.top >= 4) {
                g_ov.annotating = true;
                g_ov.sel = sel;
                g_ov.shapes.clear();
                FinishCapture(hwnd, false);
                return 0;
            }
        }

        if (wParam == VK_RETURN || wParam == 'S') {
            RECT sel = NormalizeRect(g_ov.start, g_ov.cur);
            if (sel.right - sel.left >= 4 && sel.bottom - sel.top >= 4) {
                g_ov.annotating = true;
                g_ov.sel = sel;
                g_ov.shapes.clear();
                if (wParam == 'S' && ctrl) {
                    FinishCapture(hwnd, true, true);
                    return 0;
                }
                FinishCapture(hwnd, ctrl && shift, ctrl && shift);
                return 0;
            }
            if (wParam == VK_RETURN) {
                DestroyWindow(hwnd);
                return 0;
            }
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK:
        if (!g_ov.annotating) {
            DestroyWindow(hwnd);
            CaptureFullscreen();
        }
        return 0;
    case WM_DESTROY:
        if (g_hwndTextEdit) { DestroyWindow(g_hwndTextEdit); g_hwndTextEdit = nullptr; }
        if (g_hwndPal) { DestroyWindow(g_hwndPal); g_hwndPal = nullptr; }
        if (g_ov.screen) { DeleteObject(g_ov.screen); g_ov.screen = nullptr; }
        if (g_ov.dimmed) { DeleteObject(g_ov.dimmed); g_ov.dimmed = nullptr; }
        if (g_ov.back) { DeleteObject(g_ov.back); g_ov.back = nullptr; }
        g_ov.active = false;
        g_ov.annotating = false;
        g_ov.shapes.clear();
        g_ov.selShape = -1;
        g_ov.resizeHandle = -1;
        g_ov.movingSel = false;
        g_ov.movingShape = false;
        g_ov.rotatingShape = false;
        g_ov.drawingShape = false;
        g_ov.live = Shape{};
        g_ov.hoverBtn = -1;
        g_ov.tool = TOOL_NONE;
        g_ov.dragging = false;
        g_hwndOverlay = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void StartSelection() {
    if (g_ov.active && g_hwndOverlay) {
        SetForegroundWindow(g_hwndOverlay);
        return;
    }
    
    FreezeCursorAtHotkey();

    Sleep(80);

    RECT full = VirtualScreenRect();
    g_ov.full = full;
    if (g_ov.screen) { DeleteObject(g_ov.screen); g_ov.screen = nullptr; }
    if (g_ov.dimmed) { DeleteObject(g_ov.dimmed); g_ov.dimmed = nullptr; }
    if (g_ov.back) { DeleteObject(g_ov.back); g_ov.back = nullptr; }
    g_ov.screen = CaptureScreen(full);
    if (!g_ov.screen) return;

    
    {
        int W = full.right - full.left;
        int H = full.bottom - full.top;
        g_ov.dimmed = CreateDib32(W, H);
        HDC s = CreateCompatibleDC(nullptr);
        HDC d = CreateCompatibleDC(nullptr);
        HGDIOBJ os = SelectObject(s, g_ov.screen);
        HGDIOBJ od = SelectObject(d, g_ov.dimmed);
        BitBlt(d, 0, 0, W, H, s, 0, 0, SRCCOPY);
        HDC black = CreateCompatibleDC(d);
        HBITMAP blackBmp = CreateCompatibleBitmap(d, 8, 8);
        HGDIOBJ ob = SelectObject(black, blackBmp);
        RECT tiny = {0,0,8,8};
        HBRUSH br = CreateSolidBrush(RGB(0,0,0));
        FillRect(black, &tiny, br);
        DeleteObject(br);
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 140, 0 };
        AlphaBlend(d, 0, 0, W, H, black, 0, 0, 8, 8, bf);
        SelectObject(black, ob);
        DeleteObject(blackBmp);
        DeleteDC(black);
        SelectObject(s, os);
        SelectObject(d, od);
        DeleteDC(s);
        DeleteDC(d);
    }

    g_ov.dragging = false;
    g_ov.start = {0, 0};
    g_ov.cur = {0, 0};
    if (g_set.rememberRect && g_set.lastRect.right > g_set.lastRect.left) {
        g_ov.start = { g_set.lastRect.left - full.left, g_set.lastRect.top - full.top };
        g_ov.cur   = { g_set.lastRect.right - full.left, g_set.lastRect.bottom - full.top };
    }

    WNDCLASSW wc = {};
    wc.lpfnWndProc = OverlayProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wc.style = CS_DBLCLKS;
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"LightSlopOverlay";
    RegisterClassW(&wc);

    static HBRUSH palBrush = CreateSolidBrush(RGB(32, 32, 38));
    WNDCLASSW pc = {};
    pc.lpfnWndProc = PaletteProc;
    pc.hInstance = GetModuleHandleW(nullptr);
    pc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    pc.hbrBackground = palBrush;
    pc.lpszClassName = L"LightSlopPalette";
    RegisterClassW(&pc);

    g_hwndOverlay = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"LightSlopOverlay", nullptr, WS_POPUP,
        full.left, full.top, full.right - full.left, full.bottom - full.top,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ShowWindow(g_hwndOverlay, SW_SHOW);
    UpdateWindow(g_hwndOverlay);
    SetForegroundWindow(g_hwndOverlay);
    SetFocus(g_hwndOverlay);
    g_ov.active = true;
}




static const int kPage0[] = { 1001, 1002, 1003, 1012, 1017, 1018 };
static const int kPage1[] = { 1013, 1004, 1020, 1014, 1005, 1021 };
static const int kPage2[] = { 1015, 1006, 1016, 1007, 1008, 1009, 1010, 1011 };

static void ShowTabPage(HWND hwnd, int page) {
    auto show = [hwnd](const int* ids, int n, bool vis) {
        for (int i = 0; i < n; i++)
            ShowWindow(GetDlgItem(hwnd, ids[i]), vis ? SW_SHOW : SW_HIDE);
    };
    show(kPage0, 5, page == 0);
    show(kPage1, 6, page == 1);
    show(kPage2, 8, page == 2);
}

static bool SystemLightTheme() {
    DWORD v = 0, n = 0;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"AppsUseLightTheme", nullptr, nullptr,
                         (LPBYTE)&v, &n);
        RegCloseKey(k);
    }
    return v != 0;
}

static bool ThemeIsLight() {
    if (g_set.theme == 1) return true;
    if (g_set.theme == 2) return false;
    return SystemLightTheme();
}

static struct { COLORREF bg, surf, surf2, txt, txt2, accent, accentTxt, border, check; } g_th;

static void ThemeInit() {
    if (ThemeIsLight()) {
        g_th = { RGB(0xF5,0xF5,0xF7), RGB(0xFF,0xFF,0xFF), RGB(0xE8,0xE8,0xED),
                 RGB(0x1D,0x1D,0x1F), RGB(0x6E,0x6E,0x73), RGB(0x0A,0x84,0xFF),
                 RGB(0xFF,0xFF,0xFF), RGB(0xD2,0xD2,0xD7), RGB(0x0A,0x84,0xFF) };
    } else {
        g_th = { RGB(0x1C,0x1B,0x1F), RGB(0x2A,0x2A,0x32), RGB(0x36,0x36,0x3A),
                 RGB(0xE6,0xE1,0xE5), RGB(0x93,0x8F,0x99), RGB(0x67,0x50,0xA4),
                 RGB(0xFF,0xFF,0xFF), RGB(0x44,0x44,0x48), RGB(0x67,0x50,0xA4) };
    }
}

static HBRUSH g_thBr = nullptr;
static HFONT  g_thFont = nullptr;
static DWORD  g_chkBits = 0;
static int    g_rebindTarget = 0;
static HWND   g_rebindHwnd = nullptr;

static bool ChkGet(int id) {
    if (id < 1001 || id > 1018) return false;
    return (g_chkBits >> (id - 1001)) & 1;
}
static void ChkSet(int id, bool on) {
    if (id < 1001 || id > 1018) return;
    DWORD bit = 1u << (id - 1001);
    if (on) g_chkBits |= bit; else g_chkBits &= ~bit;
}

static bool IsAutostartEnabled() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            0, KEY_READ, &k) != ERROR_SUCCESS)
        return false;
    DWORD type = 0, sz = 0;
    bool ok = RegQueryValueExW(k, L"LightSlop", nullptr, &type, nullptr, &sz) == ERROR_SUCCESS
              && type == REG_SZ;
    RegCloseKey(k);
    return ok;
}
static void SetAutostart(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return;
    if (on) {
        wchar_t path[MAX_PATH] = {};
        DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (n > 0) {
            std::wstring val = L"\"" + std::wstring(path, n) + L"\"";
            RegSetValueExW(k, L"LightSlop", 0, REG_SZ, (const BYTE*)val.c_str(),
                           (DWORD)((val.size() + 1) * sizeof(wchar_t)));
        }
    } else {
        RegDeleteValueW(k, L"LightSlop");
    }
    RegCloseKey(k);
}

static std::wstring VkName(DWORD vk) {
    switch (vk) {
    case VK_SNAPSHOT: return L"Prnt Scn";
    case VK_ESCAPE: return L"Esc";
    case VK_SPACE: return L"Space";
    case VK_RETURN: return L"Enter";
    case VK_TAB: return L"Tab";
    case VK_BACK: return L"Backspace";
    case VK_DELETE: return L"Delete";
    case VK_INSERT: return L"Insert";
    case VK_HOME: return L"Home";
    case VK_END: return L"End";
    case VK_PRIOR: return L"Page Up";
    case VK_NEXT: return L"Page Down";
    case VK_LEFT: return L"Left";
    case VK_RIGHT: return L"Right";
    case VK_UP: return L"Up";
    case VK_DOWN: return L"Down";
    case VK_LBUTTON: return L"LMB";
    case VK_RBUTTON: return L"RMB";
    case VK_MBUTTON: return L"MMB";
    case VK_XBUTTON1: return L"X1";
    case VK_XBUTTON2: return L"X2";
    case VK_F1: case VK_F2: case VK_F3: case VK_F4: case VK_F5: case VK_F6:
    case VK_F7: case VK_F8: case VK_F9: case VK_F10: case VK_F11: case VK_F12: {
        wchar_t b[8];
        swprintf(b, 8, L"F%d", vk - VK_F1 + 1);
        return b;
    }
    }
    if (vk >= '0' && vk <= '9') return std::wstring(1, (wchar_t)vk);
    if (vk >= 'A' && vk <= 'Z') return std::wstring(1, (wchar_t)vk);
    wchar_t buf[8] = {};
    GetKeyNameTextW(MapVirtualKeyW(vk, 0) << 16, buf, 8);
    return buf[0] ? buf : L"?";
}

static std::wstring HotkeyText(DWORD vk, DWORD mods) {
    std::wstring s;
    if (mods & MOD_CONTROL) s += L"Ctrl+";
    if (mods & MOD_SHIFT)   s += L"Shift+";
    if (mods & MOD_ALT)     s += L"Alt+";
    if (mods & MOD_WIN)     s += L"Win+";
    s += VkName(vk);
    return s;
}

static void UpdateHotkeyBtns(HWND hwnd) {
    SetDlgItemTextW(hwnd, 1020, HotkeyText(g_set.hkCapVk, g_set.hkCapMods).c_str());
    SetDlgItemTextW(hwnd, 1021, HotkeyText(g_set.hkFullVk, g_set.hkFullMods).c_str());
}

static const int kTitleH = 28;
static bool g_titleHot = false;
static HWND g_settingsHwnd = nullptr;

static void ThemeApplyToDialog(HWND hwnd) {
    ThemeInit();
    if (g_thBr) { DeleteObject(g_thBr); g_thBr = nullptr; }
    g_thBr = CreateSolidBrush(g_th.bg);
    SetClassLongPtrW(hwnd, GCLP_HBRBACKGROUND, (LONG_PTR)g_thBr);
    HWND tabs = GetDlgItem(hwnd, IDC_TABS);
    if (tabs) InvalidateRect(tabs, nullptr, TRUE);
    InvalidateRect(hwnd, nullptr, TRUE);
    for (HWND ch = GetWindow(hwnd, GW_CHILD); ch; ch = GetWindow(ch, GW_HWNDNEXT))
        InvalidateRect(ch, nullptr, TRUE);
    RedrawWindow(hwnd, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

static LRESULT CALLBACK TabSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                        UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bgb = CreateSolidBrush(g_th.bg);
        FillRect(dc, &rc, bgb);
        DeleteObject(bgb);
        int n = TabCtrl_GetItemCount(hwnd);
        int cur = TabCtrl_GetCurSel(hwnd);
        for (int i = 0; i < n; i++) {
            RECT ir = {};
            if (!TabCtrl_GetItemRect(hwnd, i, &ir)) continue;
            bool on = (i == cur);
            RECT rr = ir;
            rr.left += 2;
            rr.right -= 2;
            HBRUSH br = CreateSolidBrush(on ? g_th.surf : g_th.surf2);
            HPEN pn = CreatePen(PS_SOLID, 1, on ? g_th.accent : g_th.surf2);
            HGDIOBJ ob = SelectObject(dc, br);
            HGDIOBJ op = SelectObject(dc, pn);
            RoundRect(dc, rr.left + 1, rr.top + 1, rr.right - 1, rr.bottom + 4, 6, 6);
            SelectObject(dc, op); DeleteObject(pn);
            SelectObject(dc, ob); DeleteObject(br);
            if (on) {
                HPEN ul = CreatePen(PS_SOLID, 2, g_th.accent);
                HGDIOBJ oul = SelectObject(dc, ul);
                MoveToEx(dc, rr.left + 14, rr.bottom + 3, nullptr);
                LineTo(dc, rr.right - 14, rr.bottom + 3);
                SelectObject(dc, oul); DeleteObject(ul);
            }
            SetTextColor(dc, on ? g_th.txt : g_th.txt2);
            SetBkMode(dc, TRANSPARENT);
            wchar_t label[64] = {};
            TCITEMW ti = { sizeof(ti) };
            ti.mask = TCIF_TEXT;
            ti.pszText = label;
            ti.cchTextMax = 64;
            TabCtrl_GetItem(hwnd, i, &ti);
            int save = SaveDC(dc);
            IntersectClipRect(dc, rr.left + 4, rr.top, rr.right - 4, rr.bottom);
            RECT tr = rr;
            DrawTextW(dc, label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            RestoreDC(dc, save);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, TabSubclassProc, 1);
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK TrackbarSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                             UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    if (msg == WM_ERASEBKGND) return 1;
    bool jpegDim = (GetDlgCtrlID(hwnd) == 1007) && !ChkGet(1006);
    if (jpegDim) {
        switch (msg) {
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_MOUSEMOVE: case WM_KEYDOWN: case WM_KEYUP:
        case WM_CHAR: case WM_SETFOCUS: case WM_SETCURSOR:
            return (msg == WM_SETCURSOR) ? DefSubclassProc(hwnd, msg, wParam, lParam) : 0;
        }
    }
    if (msg == WM_ENABLE) { InvalidateRect(hwnd, nullptr, FALSE); return DefSubclassProc(hwnd, msg, wParam, lParam); }
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK ||
        msg == WM_MOUSEMOVE || msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR) {
        LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
        InvalidateRect(hwnd, nullptr, FALSE);
        UpdateWindow(hwnd);
        return r;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int cw = rc.right - rc.left, chh = rc.bottom - rc.top;
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP mbmp = CreateCompatibleBitmap(dc, cw, chh);
        HGDIOBJ oldBmp = SelectObject(mem, mbmp);

        HBRUSH bg = CreateSolidBrush(g_th.bg);
        FillRect(mem, &rc, bg);
        DeleteObject(bg);

        bool enabled = (IsWindowEnabled(hwnd) != FALSE) && !jpegDim;
        RECT ch = {};
        SendMessageW(hwnd, TBM_GETCHANNELRECT, 0, (LPARAM)&ch);
        RECT th = {};
        SendMessageW(hwnd, TBM_GETTHUMBRECT, 0, (LPARAM)&th);

        int cyc = (ch.top + ch.bottom) / 2;
        RECT cr = { ch.left, cyc - 2, ch.right, cyc + 3 };
        COLORREF trackCol = enabled ? g_th.surf2 : g_th.surf;
        COLORREF edgeCol  = enabled ? g_th.border : g_th.surf2;
        COLORREF fillCol  = enabled ? g_th.accent : g_th.txt2;

        HBRUSH trb = CreateSolidBrush(trackCol);
        HPEN trp = CreatePen(PS_SOLID, 1, edgeCol);
        HGDIOBJ ob = SelectObject(mem, trb);
        HGDIOBJ op = SelectObject(mem, trp);
        RoundRect(mem, cr.left, cr.top, cr.right, cr.bottom, 6, 6);
        SelectObject(mem, op); SelectObject(mem, ob);
        DeleteObject(trb); DeleteObject(trp);

        int thumbCx = (th.left + th.right) / 2;
        if (thumbCx > ch.left + 1) {
            RECT ar = { ch.left, cyc - 2, thumbCx, cyc + 3 };
            HBRUSH ab = CreateSolidBrush(fillCol);
            HPEN ap = CreatePen(PS_SOLID, 1, fillCol);
            ob = SelectObject(mem, ab); op = SelectObject(mem, ap);
            RoundRect(mem, ar.left, ar.top, ar.right, ar.bottom, 6, 6);
            SelectObject(mem, op); SelectObject(mem, ob);
            DeleteObject(ab); DeleteObject(ap);
        }

        RECT tr = th;
        InflateRect(&tr, -1, -1);
        HBRUSH thb = CreateSolidBrush(enabled ? g_th.accent : g_th.txt2);
        HPEN thp = CreatePen(PS_SOLID, 1, enabled ? g_th.accent : g_th.txt2);
        ob = SelectObject(mem, thb); op = SelectObject(mem, thp);
        RoundRect(mem, tr.left, tr.top, tr.right, tr.bottom, 8, 8);
        SelectObject(mem, op); SelectObject(mem, ob);
        DeleteObject(thb); DeleteObject(thp);

        BitBlt(dc, 0, 0, cw, chh, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(mbmp);
        DeleteDC(mem);

        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, TrackbarSubclassProc, uIdSubclass);
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

static void ApplySettingsLang(HWND hwnd) {
    SetWindowTextW(hwnd, T(L"Настройки", L"Settings"));
    SetDlgItemTextW(hwnd, 1001, T(L"Сохранять курсор на скриншоте (реальный размер)",
                                  L"Include cursor on screenshot (real size)"));
    SetDlgItemTextW(hwnd, 1002, T(L"Показывать уведомления о копировании и сохранении",
                                  L"Show copy/save notifications"));
    SetDlgItemTextW(hwnd, 1003, T(L"Сохранять позицию выделенной области",
                                  L"Remember selection rectangle"));
    SetDlgItemTextW(hwnd, 1018, T(L"Запускать при старте Windows", L"Run at Windows startup"));
    SetDlgItemTextW(hwnd, 1012, g_set.lang ? L"Language: English"
                                           : L"Язык: Русский");
    SetDlgItemTextW(hwnd, 1017, ThemeIsLight()
        ? (g_set.lang ? L"Dark theme" : L"Тёмная тема")
        : (g_set.lang ? L"Light theme" : L"Светлая тема"));
    SetDlgItemTextW(hwnd, 1013, T(L"Захват области:", L"Region capture:"));
    SetDlgItemTextW(hwnd, 1014, T(L"Полный экран:", L"Fullscreen:"));
    SetDlgItemTextW(hwnd, 1015, T(L"Формат сохранения:", L"Save format:"));
    SetDlgItemTextW(hwnd, 1006, L"JPEG");
    SetDlgItemTextW(hwnd, 1016, T(L"Качество JPEG:", L"JPEG quality:"));
    SetDlgItemTextW(hwnd, 1009, T(L"Сглаживание кисти:", L"Brush smoothing:"));
    UpdateHotkeyBtns(hwnd);

    HWND tabs = GetDlgItem(hwnd, IDC_TABS);
    if (tabs) {
        TCITEMW ti = { sizeof(ti) };
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)T(L"Основные", L"General");
        TabCtrl_SetItem(tabs, 0, &ti);
        ti.pszText = (LPWSTR)T(L"Клавиши", L"Hotkeys");
        TabCtrl_SetItem(tabs, 1, &ti);
        ti.pszText = (LPWSTR)T(L"Форматы", L"Formats");
        TabCtrl_SetItem(tabs, 2, &ti);
    }
}

#define WM_HKDONE (WM_APP + 2)

static INT_PTR CALLBACK SettingsProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_INITDIALOG: {
        g_setSnapshot = g_set;
        g_settingsHwnd = hwnd;
        {
            LONG_PTR st = GetWindowLongPtrW(hwnd, GWL_STYLE);
            st &= ~(WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
                    WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
            st |= WS_POPUP;
            SetWindowLongPtrW(hwnd, GWL_STYLE, st);
            LONG_PTR est = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            est &= ~(WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE |
                     WS_EX_STATICEDGE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
            est |= WS_EX_APPWINDOW;
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, est);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                         SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        ThemeInit();
        g_titleHot = false;
        SetWindowTextW(hwnd, L"Настройки");
        if (g_thBr) DeleteObject(g_thBr);
        g_thBr = CreateSolidBrush(g_th.bg);
        if (g_thFont) DeleteObject(g_thFont);
        g_thFont = CreateFontW(14, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                               DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

        g_chkBits = 0;
        ChkSet(1001, g_set.saveCursor);
        ChkSet(1002, g_set.notify);
        ChkSet(1003, g_set.rememberRect);
        ChkSet(1004, g_set.hotkeyCapture);
        ChkSet(1005, g_set.hotkeyFull);
        ChkSet(1006, g_set.jpeg);
        ChkSet(1018, IsAutostartEnabled());
        SendDlgItemMessageW(hwnd, 1007, TBM_SETRANGE, TRUE, MAKELPARAM(1, 100));
        SendDlgItemMessageW(hwnd, 1007, TBM_SETPOS, TRUE, g_set.jpegQuality);
        {
            HWND tbc = GetDlgItem(hwnd, 1007);
            if (tbc) { SendMessageW(tbc, WM_UPDATEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0); SetWindowSubclass(tbc, TrackbarSubclassProc, 2, 0); }
        }
        wchar_t q[16];
        swprintf(q, 16, L"%d", g_set.jpegQuality);
        SetDlgItemTextW(hwnd, 1008, q);

        SendDlgItemMessageW(hwnd, 1010, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendDlgItemMessageW(hwnd, 1010, TBM_SETPOS, TRUE, g_set.penSmooth);
        {
            HWND tbc = GetDlgItem(hwnd, 1010);
            if (tbc) { SendMessageW(tbc, WM_UPDATEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0); SetWindowSubclass(tbc, TrackbarSubclassProc, 3, 0); }
        }
        swprintf(q, 16, L"%d", g_set.penSmooth);
        SetDlgItemTextW(hwnd, 1011, q);

        HWND tabs = GetDlgItem(hwnd, IDC_TABS);
        TCITEMW ti = { sizeof(ti) };
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)T(L"Основные", L"General");
        TabCtrl_InsertItem(tabs, 0, &ti);
        ti.pszText = (LPWSTR)T(L"Клавиши", L"Hotkeys");
        TabCtrl_InsertItem(tabs, 1, &ti);
        ti.pszText = (LPWSTR)T(L"Форматы", L"Formats");
        TabCtrl_InsertItem(tabs, 2, &ti);
        SetWindowSubclass(tabs, TabSubclassProc, 1, 0);
        ApplySettingsLang(hwnd);
        {
            LONG_PTR st = GetWindowLongPtrW(tabs, GWL_STYLE);
            SetWindowLongPtrW(tabs, GWL_STYLE, st | TCS_FIXEDWIDTH);
            RECT tabrc = {};
            GetClientRect(tabs, &tabrc);
            int cw = tabrc.right - tabrc.left;
            int itemW = (cw - 6) / 3;
            if (itemW < 90) itemW = 90;
            TabCtrl_SetItemSize(tabs, itemW, 28);
        }
        ShowTabPage(hwnd, 0);

        int ids[] = { 1000,1001,1002,1003,1012,1017,1013,1004,1020,1014,1005,1021,1015,1006,1016,1008,1009,1011 };
        for (int id : ids) {
            HWND c = GetDlgItem(hwnd, id);
            if (c) SendMessageW(c, WM_SETFONT, (WPARAM)g_thFont, TRUE);
        }
        SetClassLongPtrW(hwnd, GCLP_HBRBACKGROUND, (LONG_PTR)g_thBr);
        {
            RECT wr;
            GetWindowRect(hwnd, &wr);
            SetWindowPos(hwnd, nullptr, 0, 0, wr.right - wr.left, (wr.bottom - wr.top) + kTitleH,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            for (HWND ch = GetWindow(hwnd, GW_CHILD); ch; ch = GetWindow(ch, GW_HWNDNEXT)) {
                RECT r;
                GetWindowRect(ch, &r);
                MapWindowPoints(nullptr, hwnd, (POINT*)&r, 2);
                SetWindowPos(ch, nullptr, r.left, r.top + kTitleH, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            GetWindowRect(hwnd, &wr);
            int w = wr.right - wr.left, h = wr.bottom - wr.top;
            HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi = { sizeof(mi) };
            GetMonitorInfoW(mon, &mi);
            int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w) / 2;
            int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - h) / 2;
            SetWindowPos(hwnd, nullptr, x, y, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        InvalidateRect(hwnd, nullptr, TRUE);
        return TRUE;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);

        HBRUSH bg = CreateSolidBrush(g_th.bg);
        FillRect(dc, &rc, bg);
        DeleteObject(bg);

        RECT title = { 0, 0, rc.right, kTitleH };
        HBRUSH tb = CreateSolidBrush(g_th.surf);
        FillRect(dc, &title, tb);
        DeleteObject(tb);

        HPEN ln = CreatePen(PS_SOLID, 1, g_th.border);
        HGDIOBJ ol = SelectObject(dc, ln);
        MoveToEx(dc, 0, kTitleH - 1, nullptr);
        LineTo(dc, rc.right, kTitleH - 1);
        SelectObject(dc, ol);
        DeleteObject(ln);

        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, g_th.txt);
        wchar_t cap[128] = {};
        GetWindowTextW(hwnd, cap, 128);
        RECT tr = { 12, 0, rc.right - kTitleH - 8, kTitleH };
        DrawTextW(dc, cap, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        RECT cb = { rc.right - kTitleH, 0, rc.right, kTitleH };
        if (g_titleHot) {
            HBRUSH hb = CreateSolidBrush(RGB(0xC4, 0x2B, 0x1C));
            FillRect(dc, &cb, hb);
            DeleteObject(hb);
        }
        COLORREF xc = g_titleHot ? RGB(255, 255, 255) : g_th.txt;
        HPEN xp = CreatePen(PS_SOLID, 1, xc);
        HGDIOBJ ox = SelectObject(dc, xp);
        int cx = (cb.left + cb.right) / 2;
        int cy = (cb.top + cb.bottom) / 2;
        MoveToEx(dc, cx - 5, cy - 5, nullptr);
        LineTo(dc, cx + 5, cy + 5);
        MoveToEx(dc, cx + 5, cy - 5, nullptr);
        LineTo(dc, cx - 5, cy + 5);
        SelectObject(dc, ox);
        DeleteObject(xp);

        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        RECT rc;
        GetClientRect(hwnd, &rc);
        RECT cb = { rc.right - kTitleH, 0, rc.right, kTitleH };
        bool hot = (p.y >= 0 && p.y < kTitleH && PtInRect(&cb, p));
        if (hot != g_titleHot) {
            g_titleHot = hot;
            InvalidateRect(hwnd, &cb, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT p = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (p.y >= 0 && p.y < kTitleH) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            RECT cb = { rc.right - kTitleH, 0, rc.right, kTitleH };
            if (PtInRect(&cb, p)) {
                SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                return TRUE;
            }
            ReleaseCapture();
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return TRUE;
        }
        return FALSE;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wParam;
        int cid = GetDlgCtrlID((HWND)lParam);
        bool dim = (cid == 1016 || cid == 1008) && !ChkGet(1006);
        SetTextColor(dc, dim ? g_th.txt2 : g_th.txt);
        SetBkColor(dc, g_th.bg);
        return (INT_PTR)g_thBr;
    }
    case WM_CTLCOLORDLG:
        return (INT_PTR)g_thBr;
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wParam;
        SetTextColor(dc, g_th.txt);
        SetBkColor(dc, g_th.surf);
        static HBRUSH sb = nullptr;
        if (!sb) sb = CreateSolidBrush(g_th.surf);
        return (INT_PTR)sb;
    }
    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT ds = (LPDRAWITEMSTRUCT)lParam;
        if (ds->CtlType != ODT_BUTTON) return FALSE;
        int id = ds->CtlID;
        bool pressed = (ds->itemState & ODS_SELECTED) != 0;
        bool checked = ChkGet(id);
        bool primary = (id == IDOK);
        bool isCheck = (id >= 1001 && id <= 1006) || id == 1018;
        bool isHkBtn = (id == 1020 || id == 1021);

        HDC dc = ds->hDC;
        SetBkMode(dc, TRANSPARENT);

        if (isCheck) {
            HBRUSH page = CreateSolidBrush(g_th.bg);
            FillRect(dc, &ds->rcItem, page);
            DeleteObject(page);
            int box = 14;
            int bx = ds->rcItem.left;
            int by = ds->rcItem.top + ((ds->rcItem.bottom - ds->rcItem.top) - box) / 2;
            RECT br = { bx, by, bx + box, by + box };
            HBRUSH bb = CreateSolidBrush(checked ? g_th.accent : g_th.surf);
            HPEN bp = CreatePen(PS_SOLID, 1, checked ? g_th.accent : g_th.txt2);
            HGDIOBJ ob = SelectObject(dc, bb);
            HGDIOBJ op = SelectObject(dc, bp);
            RoundRect(dc, br.left, br.top, br.right, br.bottom, 4, 4);
            SelectObject(dc, op); DeleteObject(bp);
            SelectObject(dc, ob); DeleteObject(bb);
            if (checked) {
                HPEN cp = CreatePen(PS_SOLID, 2, g_th.accentTxt);
                HGDIOBJ ocp = SelectObject(dc, cp);
                MoveToEx(dc, bx + 3, by + 7, nullptr);
                LineTo(dc, bx + 6, by + 10);
                LineTo(dc, bx + 11, by + 4);
                SelectObject(dc, ocp); DeleteObject(cp);
            }
            wchar_t buf[256] = {};
            GetWindowTextW(ds->hwndItem, buf, 256);
            if (buf[0]) {
                SetTextColor(dc, g_th.txt);
                RECT tr = ds->rcItem;
                tr.left += box + 8;
                DrawTextW(dc, buf, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            return TRUE;
        }

        COLORREF bg;
        bool rebinding = isHkBtn && g_rebindTarget != 0 &&
            ((g_rebindTarget == 1 && id == 1020) || (g_rebindTarget == 2 && id == 1021));
        if (rebinding)           bg = g_th.accent;
        else if (pressed)        bg = primary ? RGB(0x5A,0x45,0x8E) : g_th.surf2;
        else if (primary)        bg = g_th.accent;
        else                     bg = g_th.surf;

        HBRUSH br = CreateSolidBrush(bg);
        FillRect(dc, &ds->rcItem, br);
        HPEN pn = CreatePen(PS_SOLID, 1, bg);
        HGDIOBJ ob = SelectObject(dc, br);
        HGDIOBJ op = SelectObject(dc, pn);
        RoundRect(dc, ds->rcItem.left, ds->rcItem.top,
                  ds->rcItem.right, ds->rcItem.bottom, 8, 8);
        SelectObject(dc, op); DeleteObject(pn);
        SelectObject(dc, ob); DeleteObject(br);

        wchar_t buf[128] = {};
        GetWindowTextW(ds->hwndItem, buf, 128);
        SetTextColor(dc, (primary || rebinding) ? g_th.accentTxt : g_th.txt);
        RECT r = ds->rcItem;
        DrawTextW(dc, buf, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return TRUE;
    }
    case WM_UPDATEUISTATE:
        return TRUE;
    case WM_NOTIFY: {
        LPNMHDR nm = (LPNMHDR)lParam;
        if (nm->idFrom == IDC_TABS && nm->code == TCN_SELCHANGE) {
            int sel = TabCtrl_GetCurSel(GetDlgItem(hwnd, IDC_TABS));
            if (sel < 0) sel = 0;
            ShowTabPage(hwnd, sel);
            InvalidateRect(GetDlgItem(hwnd, IDC_TABS), nullptr, TRUE);
            return TRUE;
        }
        return FALSE;
    }
    case WM_CLOSE:
        SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED) {
            int cid = LOWORD(wParam);
            if (cid >= 1001 && cid <= 1006 || cid == 1018) {
                ChkSet(cid, !ChkGet(cid));
                InvalidateRect(GetDlgItem(hwnd, cid), nullptr, TRUE);
                if (cid == 1006) {
                    InvalidateRect(GetDlgItem(hwnd, 1007), nullptr, TRUE);
                    InvalidateRect(GetDlgItem(hwnd, 1016), nullptr, TRUE);
                    InvalidateRect(GetDlgItem(hwnd, 1008), nullptr, TRUE);
                }
                return TRUE;
            }
            if (cid == 1020 || cid == 1021) {
                g_rebindTarget = (cid == 1020) ? 1 : 2;
                g_rebindHwnd = hwnd;
                EnsureRebindHooks();
                SetDlgItemTextW(hwnd, cid, T(L"Нажми клавишу…", L"Press key…"));
                InvalidateRect(GetDlgItem(hwnd, cid), nullptr, TRUE);
                return TRUE;
            }
        }
        switch (LOWORD(wParam)) {
        case 1012:
            g_set.lang = !g_set.lang;
            ApplySettingsLang(hwnd);
            ShowTabPage(hwnd, 0);
            RedrawWindow(hwnd, nullptr, nullptr,
                         RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            return TRUE;
        case 1017:
            g_set.theme = ThemeIsLight() ? 2 : 1;
            SaveSettings();
            ApplySettingsLang(hwnd);
            ThemeApplyToDialog(hwnd);
            {
                HWND tabs = GetDlgItem(hwnd, IDC_TABS);
                int sel = tabs ? TabCtrl_GetCurSel(tabs) : 0;
                ShowTabPage(hwnd, sel < 0 ? 0 : sel);
            }
            RedrawWindow(hwnd, nullptr, nullptr,
                         RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            return TRUE;
        case IDOK:
            g_set.saveCursor    = ChkGet(1001);
            g_set.notify        = ChkGet(1002);
            g_set.rememberRect  = ChkGet(1003);
            g_set.hotkeyCapture = ChkGet(1004);
            g_set.hotkeyFull    = ChkGet(1005);
            g_set.jpeg          = ChkGet(1006);
            SetAutostart(ChkGet(1018));
            g_set.jpegQuality   = (int)SendDlgItemMessageW(hwnd, 1007, TBM_GETPOS, 0, 0);
            g_set.penSmooth     = (int)SendDlgItemMessageW(hwnd, 1010, TBM_GETPOS, 0, 0);
            g_rebindTarget = 0;
            g_rebindHwnd = nullptr;
            SaveSettings();
            UnregisterCaptureHotkeys(g_hwndMain);
            RegisterCaptureHotkeys(g_hwndMain);
            EndDialog(hwnd, IDOK);
            return TRUE;
        case IDCANCEL:
            g_rebindTarget = 0;
            g_rebindHwnd = nullptr;
            g_set = g_setSnapshot;
            SaveSettings();
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    case WM_HKDONE: {
        int target = (int)wParam;
        DWORD packed = (DWORD)lParam;
        DWORD vk = packed & 0xFFFF;
        DWORD mods = (packed >> 16) & 0xFFFF;
        bool invalid = (mods == 0) && ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'));
        if (invalid) {
            MessageBeep(MB_ICONWARNING);
        } else if (target == 1) {
            g_set.hkCapVk = vk;
            g_set.hkCapMods = mods;
            ChkSet(1004, true);
        } else if (target == 2) {
            g_set.hkFullVk = vk;
            g_set.hkFullMods = mods;
            ChkSet(1005, true);
        }
        g_rebindTarget = 0;
        g_rebindHwnd = nullptr;
        UpdateHotkeyBtns(hwnd);
        InvalidateRect(hwnd, nullptr, TRUE);
        return TRUE;
    }
    case WM_HSCROLL:
        if ((HWND)lParam == GetDlgItem(hwnd, 1007)) {
            wchar_t buf[16];
            int v = (int)SendDlgItemMessageW(hwnd, 1007, TBM_GETPOS, 0, 0);
            if (v < 1) v = 1;
            if (v > 100) v = 100;
            g_set.jpegQuality = v;
            swprintf(buf, 16, L"%d", v);
            SetDlgItemTextW(hwnd, 1008, buf);
            InvalidateRect((HWND)lParam, nullptr, FALSE);
            return TRUE;
        }
        if ((HWND)lParam == GetDlgItem(hwnd, 1010)) {
            wchar_t buf[16];
            int v = (int)SendDlgItemMessageW(hwnd, 1010, TBM_GETPOS, 0, 0);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            g_set.penSmooth = v;
            swprintf(buf, 16, L"%d", v);
            SetDlgItemTextW(hwnd, 1011, buf);
            InvalidateRect((HWND)lParam, nullptr, FALSE);
            return TRUE;
        }
        return FALSE;
    case WM_DESTROY:
        g_settingsHwnd = nullptr;
        g_rebindTarget = 0;
        g_rebindHwnd = nullptr;
        SetClassLongPtrW(hwnd, GCLP_HBRBACKGROUND, (LONG_PTR)(COLOR_BTNFACE + 1));
        if (g_thBr) { DeleteObject(g_thBr); g_thBr = nullptr; }
        if (g_thFont) { DeleteObject(g_thFont); g_thFont = nullptr; }
        return FALSE;
    }
    return FALSE;
}

static void CreateSettingsDialog(HWND owner) {
    (void)owner;
    if (g_settingsHwnd && IsWindow(g_settingsHwnd)) {
        ShowWindow(g_settingsHwnd, SW_RESTORE);
        SetForegroundWindow(g_settingsHwnd);
        return;
    }
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_SETTINGS),
                    nullptr, SettingsProc, 0);
}



static void ShowTrayMenu(HWND hwnd) {
    POINT pt;
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();

    MENUITEMINFOW mii = { sizeof(mii) };
    mii.fMask = MIIM_STRING | MIIM_FTYPE | MIIM_ID | MIIM_STATE;
    mii.fType = MFT_STRING;
    mii.fState = MFS_DEFAULT;
    mii.wID = IDM_CAPTURE;
    mii.dwTypeData = (LPWSTR)T(L"Сделать скриншот", L"Take screenshot");
    InsertMenuItemW(menu, (UINT)-1, TRUE, &mii);

    mii.fState = 0;
    mii.wID = IDM_FULLSCREEN;
    mii.dwTypeData = (LPWSTR)T(L"Полный экран", L"Full screen");
    InsertMenuItemW(menu, (UINT)-1, TRUE, &mii);

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_HELP, T(L"Помощь", L"Help"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_LANG, g_set.lang ? L"Язык: English" : L"Language: Русский");
    AppendMenuW(menu, MF_STRING, IDM_EXIT, T(L"Выход", L"Exit"));

    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

static void TrayAdd(HWND hwnd) {
    g_nid = {};
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = ID_TRAY;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = g_hIcon;
    wcscpy_s(g_nid.szTip, L"");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    g_trayAdded = true;
}

static void TrayRemove() {
    if (g_trayAdded) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_trayAdded = false;
    }
}




static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
        KBDLLHOOKSTRUCT* kb = (KBDLLHOOKSTRUCT*)lParam;
        if (g_rebindTarget && g_rebindHwnd) {
            DWORD vk = kb->vkCode;
            if (vk == VK_ESCAPE) {
                PostMessageW(g_rebindHwnd, WM_HKDONE, 0, 0);
                return 1;
            }
            if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN)
                return 1;
            DWORD mods = 0;
            if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
            if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
            if (GetAsyncKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
            if (GetAsyncKeyState(VK_LWIN) & 0x8000 || GetAsyncKeyState(VK_RWIN) & 0x8000) mods |= MOD_WIN;
            PostMessageW(g_rebindHwnd, WM_HKDONE, g_rebindTarget, (LPARAM)((mods << 16) | vk));
            return 1;
        }
        if (g_hwndMain) {
            DWORD mods = 0;
            if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
            if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
            if (GetAsyncKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
            if (GetAsyncKeyState(VK_LWIN) & 0x8000 || GetAsyncKeyState(VK_RWIN) & 0x8000) mods |= MOD_WIN;
            if (g_set.hotkeyCapture && kb->vkCode == g_set.hkCapVk && mods == g_set.hkCapMods) {
                PostMessageW(g_hwndMain, WM_HOTKEY, HK_CAPTURE, 0);
                return 1;
            }
            if (g_set.hotkeyFull && kb->vkCode == g_set.hkFullVk && mods == g_set.hkFullMods) {
                PostMessageW(g_hwndMain, WM_HOTKEY, HK_FULLSCREEN, 0);
                return 1;
            }
        }
    }
    return CallNextHookEx(g_llHook, nCode, wParam, lParam);
}

static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_rebindTarget && g_rebindHwnd) {
        DWORD vk = 0;
        if (wParam == WM_LBUTTONDOWN) vk = VK_LBUTTON;
        else if (wParam == WM_RBUTTONDOWN) vk = VK_RBUTTON;
        else if (wParam == WM_MBUTTONDOWN) vk = VK_MBUTTON;
        else if (wParam == WM_XBUTTONDOWN) {
            MSLLHOOKSTRUCT* ms = (MSLLHOOKSTRUCT*)lParam;
            vk = (GET_XBUTTON_WPARAM(ms->mouseData) == XBUTTON1) ? VK_XBUTTON1 : VK_XBUTTON2;
        }
        if (vk) {
            DWORD mods = 0;
            if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
            if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
            if (GetAsyncKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
            PostMessageW(g_rebindHwnd, WM_HKDONE, g_rebindTarget, (LPARAM)((mods << 16) | vk));
            return 1;
        }
    }
    if (nCode == HC_ACTION && !g_rebindTarget && g_hwndMain &&
        (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN ||
         wParam == WM_MBUTTONDOWN || wParam == WM_XBUTTONDOWN)) {
        DWORD vk = 0;
        if (wParam == WM_LBUTTONDOWN) vk = VK_LBUTTON;
        else if (wParam == WM_RBUTTONDOWN) vk = VK_RBUTTON;
        else if (wParam == WM_MBUTTONDOWN) vk = VK_MBUTTON;
        else {
            MSLLHOOKSTRUCT* ms = (MSLLHOOKSTRUCT*)lParam;
            vk = (GET_XBUTTON_WPARAM(ms->mouseData) == XBUTTON1) ? VK_XBUTTON1 : VK_XBUTTON2;
        }
        DWORD mods = 0;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
        if (GetAsyncKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
        if (g_set.hotkeyCapture && vk == g_set.hkCapVk && mods == g_set.hkCapMods) {
            PostMessageW(g_hwndMain, WM_HOTKEY, HK_CAPTURE, 0);
            return 1;
        }
        if (g_set.hotkeyFull && vk == g_set.hkFullVk && mods == g_set.hkFullMods) {
            PostMessageW(g_hwndMain, WM_HOTKEY, HK_FULLSCREEN, 0);
            return 1;
        }
    }
    return CallNextHookEx(g_llMouse, nCode, wParam, lParam);
}

static void RegisterCaptureHotkeys(HWND hwnd) {
    if (!g_llHook)
        g_llHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc,
                                     GetModuleHandleW(nullptr), 0);
    if (!g_llMouse)
        g_llMouse = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc,
                                      GetModuleHandleW(nullptr), 0);
}

static void UnregisterCaptureHotkeys(HWND hwnd) {
    if (g_llHook) {
        UnhookWindowsHookEx(g_llHook);
        g_llHook = nullptr;
    }
    if (g_llMouse) {
        UnhookWindowsHookEx(g_llMouse);
        g_llMouse = nullptr;
    }
}

static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_HOTKEY:
        if (wParam == HK_CAPTURE) StartSelection();
        else if (wParam == HK_FULLSCREEN) CaptureFullscreen();
        return 0;
    case WM_TRAYICON:
        if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) ShowTrayMenu(hwnd);
        else if (lParam == WM_LBUTTONUP) CreateSettingsDialog(hwnd);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDM_CAPTURE:    StartSelection(); return 0;
        case IDM_FULLSCREEN: CaptureFullscreen(); return 0;
        case IDM_SETTINGS:   CreateSettingsDialog(hwnd); return 0;
        case IDM_LANG:
            g_set.lang = !g_set.lang;
            SaveSettings();
            if (g_trayAdded) {
                wcscpy_s(g_nid.szTip, L"");
                Shell_NotifyIconW(NIM_MODIFY, &g_nid);
            }
            return 0;
        case IDM_HELP:
            MessageBoxW(hwnd,
                g_set.lang
                ? L"Prnt Scn — select region\n"
                  L"Shift+Prnt Scn — full screen\n"
                  L"\n"
                  L"1. Drag a region with the mouse — drawing toolbar opens\n"
                  L"2. Right: pen, line, arrow, rectangle, color, undo\n"
                  L"3. Bottom: Copy · Save · Full screen · Close\n"
                  L"\n"
                  L"Ctrl+A — select whole screen (then Ctrl+S / Ctrl+C)\n"
                  L"Ctrl+C or Enter — copy to clipboard\n"
                  L"Ctrl+S — save with file dialog\n"
                  L"Ctrl+Shift+C — auto-save Screenshot_N\n"
                  L"Ctrl+Z — undo last stroke · Delete — remove selected shape\n"
                  L"1–5 — pen, line, arrow, rectangle, cross\n"
                  L"Drag edges/corners of selection to resize · drag edge to move\n"
                  L"Click a shape to select: drag = move, knob on top = rotate\n"
                  L"Esc — deselect / clear drawings / close"
                : L"Prnt Scn — выделение области\n"
                  L"Shift+Prnt Scn — весь экран\n"
                  L"\n"
                  L"1. Выдели область мышкой — откроется панель рисования\n"
                  L"2. Справа: ручка, линия, стрелка, прямоугольник, цвет, отмена\n"
                  L"3. Снизу: Копировать · Сохранить · Во весь экран · Закрыть\n"
                  L"\n"
                L"Ctrl+A — выделить весь экран (потом Ctrl+S / Ctrl+C)\n"
                L"Ctrl+C или Enter — копировать в буфер\n"
                L"Ctrl+S — сохранить с диалогом выбора\n"
                L"Ctrl+Shift+C — авто-сохранить Screenshot_N\n"
                L"Ctrl+Z — отменить последнюю линию · Delete — удалить выбранную фигуру\n"
                L"1–5 — ручка, линия, стрелка, прямоугольник, крестик\n"
                L"Тяни края/углы выделения — менять размер · за край — двигать\n"
                L"Клик по фигуре — выбрать: тянуть = двигать, кружок сверху = поворот\n"
                L"Esc — снять выбор / стереть рисунки / закрыть",
                T(L"Помощь", L"Help"), MB_OK | MB_ICONINFORMATION);
            return 0;
        case IDM_EXIT:
            SaveSettings();
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_DESTROY:
        UnregisterCaptureHotkeys(hwnd);
        TrayRemove();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"LightSlop_SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS)
        return 0;

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    LoadSettings();
    CleanupOldScreenshots();
    LoadCursorInfo();

    g_hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP));
    if (!g_hIcon) g_hIcon = LoadIconW(nullptr, IDI_APPLICATION);

    WNDCLASSW wc = {};
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInst;
    wc.hIcon = g_hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LightSlopMain";
    RegisterClassW(&wc);

    g_hwndMain = CreateWindowExW(WS_EX_TOOLWINDOW, L"LightSlopMain", kAppName, 0,
        0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);

    TrayAdd(g_hwndMain);

    RegisterCaptureHotkeys(g_hwndMain);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return (int)msg.wParam;
}
