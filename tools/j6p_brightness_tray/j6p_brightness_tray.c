/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Samsung Galaxy J6+ (SM-J610F / j6primelte) Fluent Brightness System Tray (v1.1)
 * Native Windows 11 ARM64 Win32 + GDI+ Flat C API + WS_EX_LAYERED / UpdateLayeredWindow.
 *
 * Talks directly to j6p_backlight.sys (\\.\J6pBacklight):
 *   IOCTL_J6P_BL_GET = 0x00222000 (output: J6P_BL_INFO, 16 bytes)
 *   IOCTL_J6P_BL_SET = 0x00222004 (input:  J6P_BL_SET_REQ, 8 bytes; optional output: J6P_BL_INFO)
 *   Linear mapping: percent [5..100] <-> raw11 [64..2047] (LM3632A handles BLED_MAP=1).
 */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <shellapi.h>
#include <stdint.h>

/* ------------------------------------------------------------------------- */
/* Driver IOCTL contract (verified against drivers/j6p_backlight.c)          */
/* ------------------------------------------------------------------------- */
#define J6P_BL_DEVICE_PATH      L"\\\\.\\J6pBacklight"
#define IOCTL_J6P_BL_GET        0x00222000U
#define IOCTL_J6P_BL_SET        0x00222004U
#define J6P_BL_MODE_PERCENT     0U
#define J6P_BL_MODE_RAW11       1U

#define J6P_BL_PCT_MIN          5U
#define J6P_BL_PCT_MAX          100U
#define J6P_BL_RAW_MIN          64U
#define J6P_BL_RAW_MAX          2047U

#pragma pack(push, 1)
typedef struct _J6P_BL_INFO {
    UINT32 Percent;
    UINT32 Raw11;
    UINT8  Reg02;
    UINT8  Reg03;
    UINT8  Reg04;
    UINT8  Reg05;
    UINT8  Reg09;
    UINT8  Reg0A;
    UINT8  Reserved[2];
} J6P_BL_INFO;

typedef struct _J6P_BL_SET_REQ {
    UINT32 Mode;
    UINT32 Value;
} J6P_BL_SET_REQ;
#pragma pack(pop)

_Static_assert(sizeof(J6P_BL_INFO) == 16, "J6P_BL_INFO must be 16 bytes");
_Static_assert(sizeof(J6P_BL_SET_REQ) == 8, "J6P_BL_SET_REQ must be 8 bytes");

/* ------------------------------------------------------------------------- */
/* Minimal GDI+ Flat C API declarations (zero C++ headers / libstdc++)       */
/* ------------------------------------------------------------------------- */
typedef int GpStatus;
typedef void GpGraphics;
typedef void GpBrush;
typedef void GpSolidFill;
typedef void GpPen;
typedef void GpPath;
typedef void GpFontFamily;
typedef void GpFont;
typedef void GpStringFormat;
typedef void GpImage;
typedef void GpBitmap;

typedef struct _J6P_GDIP_STARTUP_INPUT {
    UINT32 GdiplusVersion;
    void  *DebugEventCallback;
    BOOL   SuppressBackgroundThread;
    BOOL   SuppressExternalCodecs;
} J6P_GDIP_STARTUP_INPUT;

typedef struct _J6P_RECTF {
    float X;
    float Y;
    float Width;
    float Height;
} J6P_RECTF;

#define GP_OK                              0
#define GP_COMP_SRC_OVER                   0
#define GP_COMP_SRC_COPY                   1
#define GP_SMOOTHING_ANTIALIAS             4
#define GP_PIXEL_OFFSET_HALF               4
#define GP_INTERP_HIGH_QUALITY_BILINEAR    6
#define GP_TEXT_HINT_ANTIALIAS_GRIDFIT     3
#define GP_UNIT_PIXEL                      2
#define GP_LINE_CAP_ROUND                  2
#define GP_FILL_MODE_ALTERNATE             0
#define GP_FONT_STYLE_REGULAR              0
#define GP_FONT_STYLE_BOLD                 1
#define GP_STRING_ALIGN_NEAR               0
#define GP_STRING_ALIGN_CENTER             1
#define GP_STRING_ALIGN_FAR                2
#define GP_PIXEL_FORMAT_32BPP_PARGB        0x000E200B

#ifndef WINGDIPAPI
#define WINGDIPAPI __stdcall
#endif

extern GpStatus WINGDIPAPI GdiplusStartup(ULONG_PTR *token, const J6P_GDIP_STARTUP_INPUT *input, void *output);
extern void     WINGDIPAPI GdiplusShutdown(ULONG_PTR token);
extern GpStatus WINGDIPAPI GdipGetImageGraphicsContext(GpImage *image, GpGraphics **graphics);
extern GpStatus WINGDIPAPI GdipDeleteGraphics(GpGraphics *graphics);
extern GpStatus WINGDIPAPI GdipSetCompositingMode(GpGraphics *graphics, int compositingMode);
extern GpStatus WINGDIPAPI GdipSetSmoothingMode(GpGraphics *graphics, int smoothingMode);
extern GpStatus WINGDIPAPI GdipSetPixelOffsetMode(GpGraphics *graphics, int pixelOffsetMode);
extern GpStatus WINGDIPAPI GdipSetInterpolationMode(GpGraphics *graphics, int interpolationMode);
extern GpStatus WINGDIPAPI GdipSetTextRenderingHint(GpGraphics *graphics, int hint);
extern GpStatus WINGDIPAPI GdipGraphicsClear(GpGraphics *graphics, UINT32 color);
extern GpStatus WINGDIPAPI GdipCreateSolidFill(UINT32 color, GpSolidFill **brush);
extern GpStatus WINGDIPAPI GdipDeleteBrush(GpBrush *brush);
extern GpStatus WINGDIPAPI GdipCreatePen1(UINT32 color, float width, int unit, GpPen **pen);
extern GpStatus WINGDIPAPI GdipSetPenStartCap(GpPen *pen, int startCap);
extern GpStatus WINGDIPAPI GdipSetPenEndCap(GpPen *pen, int endCap);
extern GpStatus WINGDIPAPI GdipDeletePen(GpPen *pen);
extern GpStatus WINGDIPAPI GdipDrawLine(GpGraphics *graphics, GpPen *pen, float x1, float y1, float x2, float y2);
extern GpStatus WINGDIPAPI GdipDrawEllipse(GpGraphics *graphics, GpPen *pen, float x, float y, float width, float height);
extern GpStatus WINGDIPAPI GdipFillEllipse(GpGraphics *graphics, GpBrush *brush, float x, float y, float width, float height);
extern GpStatus WINGDIPAPI GdipCreatePath(int brushMode, GpPath **path);
extern GpStatus WINGDIPAPI GdipDeletePath(GpPath *path);
extern GpStatus WINGDIPAPI GdipAddPathArc(GpPath *path, float x, float y, float width, float height, float startAngle, float sweepAngle);
extern GpStatus WINGDIPAPI GdipClosePathFigure(GpPath *path);
extern GpStatus WINGDIPAPI GdipFillPath(GpGraphics *graphics, GpBrush *brush, GpPath *path);
extern GpStatus WINGDIPAPI GdipDrawPath(GpGraphics *graphics, GpPen *pen, GpPath *path);
extern GpStatus WINGDIPAPI GdipCreateFontFamilyFromName(const WCHAR *name, void *fontCollection, GpFontFamily **fontFamily);
extern GpStatus WINGDIPAPI GdipDeleteFontFamily(GpFontFamily *fontFamily);
extern GpStatus WINGDIPAPI GdipCreateFont(const GpFontFamily *fontFamily, float emSize, int style, int unit, GpFont **font);
extern GpStatus WINGDIPAPI GdipDeleteFont(GpFont *font);
extern GpStatus WINGDIPAPI GdipCreateStringFormat(int formatAttributes, LANGID language, GpStringFormat **format);
extern GpStatus WINGDIPAPI GdipSetStringFormatAlign(GpStringFormat *format, int align);
extern GpStatus WINGDIPAPI GdipSetStringFormatLineAlign(GpStringFormat *format, int align);
extern GpStatus WINGDIPAPI GdipDeleteStringFormat(GpStringFormat *format);
extern GpStatus WINGDIPAPI GdipDrawString(GpGraphics *graphics, const WCHAR *str, int length, const GpFont *font, const J6P_RECTF *layoutRect, const GpStringFormat *stringFormat, const GpBrush *brush);
extern GpStatus WINGDIPAPI GdipDrawImageRect(GpGraphics *graphics, GpImage *image, float x, float y, float width, float height);
extern GpStatus WINGDIPAPI GdipCreateBitmapFromScan0(int width, int height, int stride, int format, BYTE *scan0, GpBitmap **bitmap);
extern GpStatus WINGDIPAPI GdipDisposeImage(GpImage *image);
extern GpStatus WINGDIPAPI GdipCreateHICONFromBitmap(GpBitmap *bitmap, HICON *hicon);

typedef BOOL (WINAPI *PFN_SetProcessDpiAwarenessContext)(HANDLE);
typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

/* ------------------------------------------------------------------------- */
/* App constants                                                             */
/* ------------------------------------------------------------------------- */
#define MUTEX_NAME          L"Local\\J6P_Brightness_Tray_SingleInstance"
#define MSG_WND_CLASS       L"J6pBrightnessTrayMsgWnd"
#define FLYOUT_WND_CLASS    L"J6pBrightnessTrayFlyoutWnd"

#define REG_PERSONALIZE     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"
#define REG_DWM             L"Software\\Microsoft\\Windows\\DWM"
#define REG_RUN_KEY         L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define REG_RUN_VALUE       L"J6pBrightnessTray"
#define REG_APP_KEY         L"Software\\J6P\\Backlight"
#define REG_LAST_PCT_VALUE  L"LastPercent"

#define ID_TRAY_ICON        1U
#define WM_APP_TRAY         (WM_APP + 1)
#define WM_APP_SHOW_FLYOUT  (WM_APP + 2)

#define TIMER_SAVE_REG      1U
#define TIMER_ANIM          2U
#define SAVE_DEBOUNCE_MS    400U
#define ANIM_TICK_MS        16U
#define ANIM_OPEN_MS        150.0f
#define ANIM_CLOSE_MS       110.0f
#define I2C_THROTTLE_MS     28ULL
#define TOGGLE_DEBOUNCE_MS  220ULL

#define IDM_REFRESH         1001
#define IDM_AUTOSTART       1002
#define IDM_EXIT            1003

/* Visible card size + transparent shadow margin on all 4 sides */
#define CARD_LOGICAL_W      344
#define CARD_LOGICAL_H      136
#define SHADOW_PAD_LOGICAL  12
#define WIN_LOGICAL_W       (CARD_LOGICAL_W + SHADOW_PAD_LOGICAL * 2)
#define WIN_LOGICAL_H       (CARD_LOGICAL_H + SHADOW_PAD_LOGICAL * 2)
#define TRAY_MARGIN_LOGICAL 12

typedef enum _J6P_ANIM_STATE {
    ANIM_HIDDEN = 0,
    ANIM_OPENING,
    ANIM_OPEN,
    ANIM_CLOSING
} J6P_ANIM_STATE;

/* Preset pills */
static const UINT32 kPresets[4] = { 15U, 40U, 75U, 100U };

/* Exact 8-ray unit vectors (zero libm dependency) */
static const float kRayDx[8] = {
     1.0f,  0.70710678f,  0.0f, -0.70710678f,
    -1.0f, -0.70710678f,  0.0f,  0.70710678f
};
static const float kRayDy[8] = {
     0.0f,  0.70710678f,  1.0f,  0.70710678f,
     0.0f, -0.70710678f, -1.0f, -0.70710678f
};

/* ------------------------------------------------------------------------- */
/* Color palette & global state                                              */
/* ------------------------------------------------------------------------- */
typedef struct _J6P_THEME {
    BOOL   AppsLight;
    BOOL   SystemLight;
    UINT32 Bg;
    UINT32 Border;
    UINT32 TextPrimary;
    UINT32 TextSecondary;
    UINT32 Track;
    UINT32 PresetBg;
    UINT32 PresetHover;
    UINT32 Accent;
    UINT32 AccentHover;
    UINT32 ThumbOuter;
    UINT32 ThumbRing;
    UINT32 TrayIconColor;
} J6P_THEME;

static HWND                g_hMsgWnd = NULL;
static HWND                g_hFlyout = NULL;
static HICON               g_hTrayIcon = NULL;
static UINT                g_uTaskbarCreated = 0;
static ULONG_PTR           g_gdipToken = 0;
static PFN_GetDpiForWindow g_pGetDpiForWindow = NULL;

static J6P_THEME           g_theme;
static UINT                g_dpi = 96U;
static BOOL                g_driverAvailable = FALSE;
static UINT32              g_percent = 75U;
static UINT32              g_lastSentRaw11 = 0xFFFFFFFFU;
static ULONGLONG           g_lastSetTick = 0ULL;
static ULONGLONG           g_lastDeactivateTick = 0ULL;

static J6P_ANIM_STATE      g_animState = ANIM_HIDDEN;
static ULONGLONG           g_animStartTick = 0ULL;
static float               g_animStartT = 0.0f;
static float               g_animOpenness = 0.0f; /* 0 = closed, 1 = open */
static int                 g_targetWinX = 0;
static int                 g_targetWinY = 0;

/* Layered window top-down 32-bit PARGB DIB + cached 1:1 card bitmap */
static int                 g_surfW = 0;
static int                 g_surfH = 0;
static HDC                 g_dibDc = NULL;
static HBITMAP             g_dibBmp = NULL;
static HGDIOBJ             g_dibOldBmp = NULL;
static BYTE               *g_dibBits = NULL;
static GpBitmap           *g_dibGdipBmp = NULL;
static BYTE               *g_cardBits = NULL;
static GpBitmap           *g_cachedCardBmp = NULL;

static BOOL                g_dragging = FALSE;
static BOOL                g_thumbHover = FALSE;
static int                 g_presetHover = -1;
static BOOL                g_dirtySave = FALSE;
static BOOL                g_trackingMouseLeave = FALSE;

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */
static UINT32 ClampPercent(int pct)
{
    if (pct < (int)J6P_BL_PCT_MIN) return J6P_BL_PCT_MIN;
    if (pct > (int)J6P_BL_PCT_MAX) return J6P_BL_PCT_MAX;
    return (UINT32)pct;
}

static UINT32 PercentToRaw11(UINT32 pct)
{
    if (pct <= J6P_BL_PCT_MIN) return J6P_BL_RAW_MIN;
    if (pct >= J6P_BL_PCT_MAX) return J6P_BL_RAW_MAX;
    UINT32 raw = J6P_BL_RAW_MIN + ((pct - J6P_BL_PCT_MIN) * 1983U + 47U) / 95U;
    if (raw < J6P_BL_RAW_MIN) raw = J6P_BL_RAW_MIN;
    if (raw > J6P_BL_RAW_MAX) raw = J6P_BL_RAW_MAX;
    return raw;
}

static UINT32 Raw11ToPercent(UINT32 raw11)
{
    if (raw11 <= J6P_BL_RAW_MIN) return J6P_BL_PCT_MIN;
    if (raw11 >= J6P_BL_RAW_MAX) return J6P_BL_PCT_MAX;
    UINT32 pct = J6P_BL_PCT_MIN + ((raw11 - J6P_BL_RAW_MIN) * 95U + 991U) / 1983U;
    return ClampPercent((int)pct);
}

static float Cbrt01(float x)
{
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    float r = x;
    for (int i = 0; i < 6; ++i)
        r = (2.0f * r + x / (r * r)) / 3.0f;
    return r;
}

static int ScalePx(int logical)
{
    return MulDiv(logical, (int)g_dpi, 96);
}

static float ScaleF(float logical)
{
    return logical * ((float)g_dpi / 96.0f);
}

static UINT GetWindowDpiSafe(HWND hwnd)
{
    if (g_pGetDpiForWindow && hwnd) {
        UINT d = g_pGetDpiForWindow(hwnd);
        if (d >= 72U && d <= 480U)
            return d;
    }
    HDC hdc = GetDC(hwnd);
    UINT d = hdc ? (UINT)GetDeviceCaps(hdc, LOGPIXELSX) : 96U;
    if (hdc) ReleaseDC(hwnd, hdc);
    return (d >= 72U && d <= 480U) ? d : 96U;
}

/* ------------------------------------------------------------------------- */
/* Registry helpers (Theme, Accent, Persistence, Autostart)                  */
/* ------------------------------------------------------------------------- */
static BOOL ReadRegDword(HKEY root, const WCHAR *subKey, const WCHAR *valueName, DWORD *outVal)
{
    HKEY hKey = NULL;
    if (RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
        return FALSE;
    DWORD type = 0;
    DWORD size = sizeof(DWORD);
    DWORD val = 0;
    LONG rc = RegQueryValueExW(hKey, valueName, NULL, &type, (LPBYTE)&val, &size);
    RegCloseKey(hKey);
    if (rc == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(DWORD)) {
        *outVal = val;
        return TRUE;
    }
    return FALSE;
}

static void WriteRegDword(HKEY root, const WCHAR *subKey, const WCHAR *valueName, DWORD val)
{
    HKEY hKey = NULL;
    if (RegCreateKeyExW(root, subKey, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExW(hKey, valueName, 0, REG_DWORD, (const BYTE *)&val, sizeof(val));
    RegCloseKey(hKey);
}

static void RefreshThemeFromRegistry(void)
{
    DWORD appsLight = 0;
    DWORD sysLight = 0;
    DWORD accentAbgr = 0;

    if (!ReadRegDword(HKEY_CURRENT_USER, REG_PERSONALIZE, L"AppsUseLightTheme", &appsLight))
        appsLight = 0;
    if (!ReadRegDword(HKEY_CURRENT_USER, REG_PERSONALIZE, L"SystemUsesLightTheme", &sysLight))
        sysLight = appsLight;

    g_theme.AppsLight   = (appsLight != 0);
    g_theme.SystemLight = (sysLight != 0);

    if (g_theme.AppsLight) {
        g_theme.Bg            = 0xFFF9F9F9U;
        g_theme.Border        = 0xFFDCDCDCU;
        g_theme.TextPrimary   = 0xFF1A1A1AU;
        g_theme.TextSecondary = 0xFF5E5E5EU;
        g_theme.Track         = 0xFFC4C4C4U;
        g_theme.PresetBg      = 0xFFEFEFEFU;
        g_theme.PresetHover   = 0xFFE5E5E5U;
        g_theme.ThumbOuter    = 0xFFFFFFFFU;
        g_theme.ThumbRing     = 0xFFD0D0D0U;
        g_theme.Accent        = 0xFF0067C0U;
    } else {
        g_theme.Bg            = 0xFF242424U;
        g_theme.Border        = 0xFF3A3A3AU;
        g_theme.TextPrimary   = 0xFFF3F3F3U;
        g_theme.TextSecondary = 0xFFA6A6A6U;
        g_theme.Track         = 0xFF5A5A5AU;
        g_theme.PresetBg      = 0xFF2F2F2FU;
        g_theme.PresetHover   = 0xFF3A3A3AU;
        g_theme.ThumbOuter    = 0xFF454545U;
        g_theme.ThumbRing     = 0xFF606060U;
        g_theme.Accent        = 0xFF60CDFFU;
    }

    if (ReadRegDword(HKEY_CURRENT_USER, REG_DWM, L"AccentColor", &accentAbgr)) {
        /* Windows stores DWM AccentColor as 0xAABBGGRR — swap R and B channels */
        UINT32 r = accentAbgr & 0xFFU;
        UINT32 g = (accentAbgr >> 8) & 0xFFU;
        UINT32 b = (accentAbgr >> 16) & 0xFFU;
        g_theme.Accent = 0xFF000000U | (r << 16) | (g << 8) | b;
    }

    g_theme.AccentHover = (g_theme.Accent & 0x00FFFFFFU) | (g_theme.AppsLight ? 0x24000000U : 0x33000000U);
    g_theme.TrayIconColor = g_theme.SystemLight ? 0xFF1A1A1AU : 0xFFFFFFFFU;
}

static BOOL IsAutostartEnabled(void)
{
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN_KEY, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
        return FALSE;
    DWORD type = 0;
    DWORD size = 0;
    LONG rc = RegQueryValueExW(hKey, REG_RUN_VALUE, NULL, &type, NULL, &size);
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && size > sizeof(WCHAR));
}

static void SetAutostartEnabled(BOOL enable)
{
    HKEY hKey = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_RUN_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) != ERROR_SUCCESS)
        return;
    if (enable) {
        WCHAR exePath[MAX_PATH];
        DWORD len = GetModuleFileNameW(NULL, exePath, MAX_PATH);
        if (len > 0 && len < MAX_PATH - 4) {
            WCHAR quoted[MAX_PATH + 4];
            wsprintfW(quoted, L"\"%s\"", exePath);
            DWORD bytes = (DWORD)((lstrlenW(quoted) + 1) * sizeof(WCHAR));
            RegSetValueExW(hKey, REG_RUN_VALUE, 0, REG_SZ, (const BYTE *)quoted, bytes);
        }
    } else {
        RegDeleteValueW(hKey, REG_RUN_VALUE);
    }
    RegCloseKey(hKey);
}

static void ScheduleSaveLastPercent(void)
{
    if (!g_driverAvailable)
        return;
    g_dirtySave = TRUE;
    if (g_hMsgWnd)
        SetTimer(g_hMsgWnd, TIMER_SAVE_REG, SAVE_DEBOUNCE_MS, NULL);
}

static void FlushSaveLastPercent(void)
{
    if (g_hMsgWnd)
        KillTimer(g_hMsgWnd, TIMER_SAVE_REG);
    if (!g_dirtySave)
        return;
    g_dirtySave = FALSE;
    WriteRegDword(HKEY_CURRENT_USER, REG_APP_KEY, REG_LAST_PCT_VALUE, (DWORD)ClampPercent((int)g_percent));
}

/* ------------------------------------------------------------------------- */
/* Driver I/O                                                                */
/* ------------------------------------------------------------------------- */
static HANDLE OpenBacklightDevice(void)
{
    return CreateFileW(
        J6P_BL_DEVICE_PATH,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL,
        OPEN_EXISTING,
        0,
        NULL);
}

static BOOL QueryDriverBrightness(void)
{
    HANDLE h = OpenBacklightDevice();
    if (h == INVALID_HANDLE_VALUE) {
        g_driverAvailable = FALSE;
        return FALSE;
    }

    J6P_BL_INFO info;
    DWORD returned = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_J6P_BL_GET, NULL, 0, &info, sizeof(info), &returned, NULL);
    CloseHandle(h);

    if (!ok || returned < sizeof(info)) {
        g_driverAvailable = FALSE;
        return FALSE;
    }

    g_driverAvailable = TRUE;
    g_percent = Raw11ToPercent(info.Raw11);
    g_lastSentRaw11 = info.Raw11;
    return TRUE;
}

static BOOL SendSetPercent(UINT32 pct, BOOL forceFlush)
{
    UINT32 clamped = ClampPercent((int)pct);
    UINT32 raw11 = PercentToRaw11(clamped);

    if (!forceFlush) {
        if (raw11 == g_lastSentRaw11)
            return TRUE;
        ULONGLONG now = GetTickCount64();
        if ((now - g_lastSetTick) < I2C_THROTTLE_MS)
            return TRUE;
    } else if (raw11 == g_lastSentRaw11 && g_driverAvailable) {
        return TRUE;
    }

    HANDLE h = OpenBacklightDevice();
    if (h == INVALID_HANDLE_VALUE) {
        g_driverAvailable = FALSE;
        return FALSE;
    }

    J6P_BL_SET_REQ req;
    req.Mode = J6P_BL_MODE_PERCENT;
    req.Value = clamped;

    J6P_BL_INFO rb;
    DWORD returned = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_J6P_BL_SET, &req, sizeof(req), &rb, sizeof(rb), &returned, NULL);
    CloseHandle(h);

    if (!ok) {
        g_driverAvailable = FALSE;
        return FALSE;
    }

    g_driverAvailable = TRUE;
    g_lastSetTick = GetTickCount64();
    if (returned >= sizeof(rb))
        g_lastSentRaw11 = rb.Raw11;
    else
        g_lastSentRaw11 = raw11;
    return TRUE;
}

/* ------------------------------------------------------------------------- */
/* Surface buffer management (top-down 32-bit PARGB DIB + cached card)       */
/* ------------------------------------------------------------------------- */
static void FreeSurfaces(void)
{
    if (g_dibGdipBmp) { GdipDisposeImage((GpImage *)g_dibGdipBmp); g_dibGdipBmp = NULL; }
    if (g_cachedCardBmp) { GdipDisposeImage((GpImage *)g_cachedCardBmp); g_cachedCardBmp = NULL; }
    if (g_cardBits) { HeapFree(GetProcessHeap(), 0, g_cardBits); g_cardBits = NULL; }
    if (g_dibDc) {
        if (g_dibOldBmp) { SelectObject(g_dibDc, g_dibOldBmp); g_dibOldBmp = NULL; }
        DeleteDC(g_dibDc);
        g_dibDc = NULL;
    }
    if (g_dibBmp) { DeleteObject(g_dibBmp); g_dibBmp = NULL; }
    g_dibBits = NULL;
    g_surfW = 0;
    g_surfH = 0;
}

static BOOL EnsureSurfaces(int w, int h)
{
    if (w <= 0 || h <= 0)
        return FALSE;
    if (g_surfW == w && g_surfH == h && g_dibDc && g_dibBmp && g_dibBits && g_dibGdipBmp && g_cardBits && g_cachedCardBmp)
        return TRUE;

    FreeSurfaces();

    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC hdcScreen = GetDC(NULL);
    g_dibDc = CreateCompatibleDC(hdcScreen);
    void *bits = NULL;
    g_dibBmp = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (hdcScreen) ReleaseDC(NULL, hdcScreen);

    if (!g_dibDc || !g_dibBmp || !bits) {
        FreeSurfaces();
        return FALSE;
    }

    g_dibBits = (BYTE *)bits;
    g_dibOldBmp = SelectObject(g_dibDc, g_dibBmp);

    SIZE_T byteCount = (SIZE_T)w * (SIZE_T)h * 4U;
    g_cardBits = (BYTE *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, byteCount);
    if (!g_cardBits) {
        FreeSurfaces();
        return FALSE;
    }

    if (GdipCreateBitmapFromScan0(w, h, w * 4, GP_PIXEL_FORMAT_32BPP_PARGB, g_dibBits, &g_dibGdipBmp) != GP_OK ||
        GdipCreateBitmapFromScan0(w, h, w * 4, GP_PIXEL_FORMAT_32BPP_PARGB, g_cardBits, &g_cachedCardBmp) != GP_OK) {
        FreeSurfaces();
        return FALSE;
    }

    g_surfW = w;
    g_surfH = h;
    return TRUE;
}

/* ------------------------------------------------------------------------- */
/* GDI+ drawing primitives                                                   */
/* ------------------------------------------------------------------------- */
static void AddRoundedRectPath(GpPath *path, float x, float y, float w, float h, float r)
{
    float d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    GdipAddPathArc(path, x, y, d, d, 180.0f, 90.0f);
    GdipAddPathArc(path, x + w - d, y, d, d, 270.0f, 90.0f);
    GdipAddPathArc(path, x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    GdipAddPathArc(path, x, y + h - d, d, d, 90.0f, 90.0f);
    GdipClosePathFigure(path);
}

static void DrawSunGlyph(GpGraphics *g, float cx, float cy, float size, UINT32 argb, float strokeW)
{
    float coreR = size * 0.21f;
    float rayIn = size * 0.34f;
    float rayOut = size * 0.465f;

    GpPen *pen = NULL;
    if (GdipCreatePen1(argb, strokeW, GP_UNIT_PIXEL, &pen) != GP_OK || !pen)
        return;
    GdipSetPenStartCap(pen, GP_LINE_CAP_ROUND);
    GdipSetPenEndCap(pen, GP_LINE_CAP_ROUND);

    GdipDrawEllipse(g, pen, cx - coreR, cy - coreR, coreR * 2.0f, coreR * 2.0f);
    for (int i = 0; i < 8; ++i) {
        GdipDrawLine(
            g, pen,
            cx + kRayDx[i] * rayIn,  cy + kRayDy[i] * rayIn,
            cx + kRayDx[i] * rayOut, cy + kRayDy[i] * rayOut);
    }
    GdipDeletePen(pen);
}

static GpFontFamily *CreateUiFontFamily(void)
{
    GpFontFamily *fam = NULL;
    if (GdipCreateFontFamilyFromName(L"Segoe UI Variable Text", NULL, &fam) == GP_OK && fam)
        return fam;
    fam = NULL;
    if (GdipCreateFontFamilyFromName(L"Segoe UI", NULL, &fam) == GP_OK && fam)
        return fam;
    return NULL;
}

static HICON CreateTraySunIcon(UINT32 argb)
{
    int cx = GetSystemMetrics(SM_CXSMICON);
    int cy = GetSystemMetrics(SM_CYSMICON);
    if (cx < 16) cx = 16;
    if (cy < 16) cy = 16;

    GpBitmap *bmp = NULL;
    if (GdipCreateBitmapFromScan0(cx, cy, 0, GP_PIXEL_FORMAT_32BPP_PARGB, NULL, &bmp) != GP_OK || !bmp)
        return NULL;

    GpGraphics *g = NULL;
    HICON hIcon = NULL;
    if (GdipGetImageGraphicsContext((GpImage *)bmp, &g) == GP_OK && g) {
        GdipSetCompositingMode(g, GP_COMP_SRC_COPY);
        GdipGraphicsClear(g, 0x00000000U);
        GdipSetCompositingMode(g, GP_COMP_SRC_OVER);
        GdipSetSmoothingMode(g, GP_SMOOTHING_ANTIALIAS);
        GdipSetPixelOffsetMode(g, GP_PIXEL_OFFSET_HALF);
        float sz = (float)(cx < cy ? cx : cy);
        /* Crisp 1.5–1.8 px logical stroke matching native Wi-Fi/Volume/Battery icons */
        float stroke = 1.65f * (sz / 16.0f);
        DrawSunGlyph(g, sz * 0.5f, sz * 0.5f, sz * 0.92f, argb, stroke);
        GdipDeleteGraphics(g);
        GdipCreateHICONFromBitmap(bmp, &hIcon);
    }
    GdipDisposeImage((GpImage *)bmp);
    return hIcon;
}

/* ------------------------------------------------------------------------- */
/* System tray management                                                    */
/* ------------------------------------------------------------------------- */
static void UpdateTrayTooltipAndIcon(BOOL addIcon, BOOL rebuildIcon)
{
    if (!g_hMsgWnd)
        return;

    if (rebuildIcon || !g_hTrayIcon) {
        HICON newIcon = CreateTraySunIcon(g_theme.TrayIconColor);
        if (newIcon) {
            if (g_hTrayIcon) DestroyIcon(g_hTrayIcon);
            g_hTrayIcon = newIcon;
        }
    }

    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hMsgWnd;
    nid.uID = ID_TRAY_ICON;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = g_hTrayIcon;
    if (g_driverAvailable)
        wsprintfW(nid.szTip, L"J6+ Brightness: %u%%", g_percent);
    else
        lstrcpynW(nid.szTip, L"J6+ Brightness: Driver unavailable", ARRAYSIZE(nid.szTip));

    Shell_NotifyIconW(addIcon ? NIM_ADD : NIM_MODIFY, &nid);
}

static void RemoveTrayIcon(void)
{
    if (!g_hMsgWnd)
        return;
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hMsgWnd;
    nid.uID = ID_TRAY_ICON;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    if (g_hTrayIcon) {
        DestroyIcon(g_hTrayIcon);
        g_hTrayIcon = NULL;
    }
}

/* ------------------------------------------------------------------------- */
/* Layout geometry (offset by transparent shadow pad)                        */
/* ------------------------------------------------------------------------- */
static void GetSliderGeometry(RECT *outHitRect, float *outTrackLeft, float *outTrackRight, float *outTrackCy)
{
    int pad = ScalePx(SHADOW_PAD_LOGICAL);
    int innerPadX = ScalePx(20);
    int cardW = ScalePx(CARD_LOGICAL_W);
    int hitTop = pad + ScalePx(42);
    int hitH = ScalePx(40);
    if (outHitRect) {
        outHitRect->left = pad + innerPadX - ScalePx(8);
        outHitRect->right = pad + cardW - innerPadX + ScalePx(8);
        outHitRect->top = hitTop;
        outHitRect->bottom = hitTop + hitH;
    }
    if (outTrackLeft)  *outTrackLeft  = (float)(pad + innerPadX);
    if (outTrackRight) *outTrackRight = (float)(pad + cardW - innerPadX);
    if (outTrackCy)    *outTrackCy    = (float)(hitTop + hitH / 2);
}

static void GetPresetRect(int idx, RECT *outRc)
{
    int pad = ScalePx(SHADOW_PAD_LOGICAL);
    int innerPadX = ScalePx(20);
    int gap = ScalePx(8);
    int cardW = ScalePx(CARD_LOGICAL_W);
    int totalW = cardW - innerPadX * 2;
    int btnW = (totalW - gap * 3) / 4;
    int top = pad + ScalePx(92);
    int btnH = ScalePx(28);
    outRc->left = pad + innerPadX + idx * (btnW + gap);
    outRc->right = (idx == 3) ? (pad + cardW - innerPadX) : (outRc->left + btnW);
    outRc->top = top;
    outRc->bottom = top + btnH;
}

static UINT32 PercentFromX(int x)
{
    float left = 0.0f, right = 0.0f;
    GetSliderGeometry(NULL, &left, &right, NULL);
    float thumbPad = ScaleF(10.0f);
    float usLeft = left + thumbPad;
    float usRight = right - thumbPad;
    if (usRight <= usLeft) return g_percent;
    float t = ((float)x - usLeft) / (usRight - usLeft);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    int pct = (int)(5.0f + t * 95.0f + 0.5f);
    return ClampPercent(pct);
}

/* ------------------------------------------------------------------------- */
/* Layered rendering (card + soft shadow + animation compositor)             */
/* ------------------------------------------------------------------------- */
static void RenderCardToCache(void)
{
    int w = ScalePx(WIN_LOGICAL_W);
    int h = ScalePx(WIN_LOGICAL_H);
    if (!EnsureSurfaces(w, h))
        return;

    float pad = (float)ScalePx(SHADOW_PAD_LOGICAL);
    float cardW = (float)ScalePx(CARD_LOGICAL_W);
    float cardH = (float)ScalePx(CARD_LOGICAL_H);
    float cornerR = ScaleF(8.0f);

    GpGraphics *g = NULL;
    if (GdipGetImageGraphicsContext((GpImage *)g_cachedCardBmp, &g) != GP_OK || !g)
        return;

    /* Clear entire canvas to alpha = 0 so outer rounded corners are 100% transparent */
    GdipSetCompositingMode(g, GP_COMP_SRC_COPY);
    GdipGraphicsClear(g, 0x00000000U);
    GdipSetCompositingMode(g, GP_COMP_SRC_OVER);
    GdipSetSmoothingMode(g, GP_SMOOTHING_ANTIALIAS);
    GdipSetPixelOffsetMode(g, GP_PIXEL_OFFSET_HALF);
    GdipSetTextRenderingHint(g, GP_TEXT_HINT_ANTIALIAS_GRIDFIT);

    /* Soft multi-layer drop shadow strictly within the transparent pad */
    const UINT32 shadowBaseAlpha = g_theme.AppsLight ? 0x0AU : 0x16U;
    for (int i = 5; i >= 1; --i) {
        float spread = ScaleF((float)i * 1.9f);
        float offsetY = ScaleF(1.5f + (float)i * 0.45f);
        UINT32 alpha = shadowBaseAlpha + (UINT32)((6 - i) * (g_theme.AppsLight ? 1 : 2));
        GpPath *shPath = NULL;
        GpSolidFill *shBr = NULL;
        if (GdipCreatePath(GP_FILL_MODE_ALTERNATE, &shPath) == GP_OK && shPath) {
            AddRoundedRectPath(shPath, pad - spread, pad - spread * 0.65f + offsetY,
                               cardW + spread * 2.0f, cardH + spread * 1.65f, cornerR + spread);
            if (GdipCreateSolidFill(alpha << 24, &shBr) == GP_OK && shBr) {
                GdipFillPath(g, shBr, shPath);
                GdipDeleteBrush(shBr);
            }
            GdipDeletePath(shPath);
        }
    }

    /* Rounded card body */
    GpPath *cardPath = NULL;
    if (GdipCreatePath(GP_FILL_MODE_ALTERNATE, &cardPath) == GP_OK && cardPath) {
        AddRoundedRectPath(cardPath, pad, pad, cardW, cardH, cornerR);
        GpSolidFill *bgBr = NULL;
        if (GdipCreateSolidFill(g_theme.Bg, &bgBr) == GP_OK && bgBr) {
            GdipFillPath(g, bgBr, cardPath);
            GdipDeleteBrush(bgBr);
        }
        GdipDeletePath(cardPath);
    }

    /* Crisp 1px card border */
    GpPen *borderPen = NULL;
    if (GdipCreatePen1(g_theme.Border, 1.0f, GP_UNIT_PIXEL, &borderPen) == GP_OK && borderPen) {
        GpPath *bPath = NULL;
        if (GdipCreatePath(GP_FILL_MODE_ALTERNATE, &bPath) == GP_OK && bPath) {
            AddRoundedRectPath(bPath, pad + 0.5f, pad + 0.5f, cardW - 1.0f, cardH - 1.0f, cornerR);
            GdipDrawPath(g, borderPen, bPath);
            GdipDeletePath(bPath);
        }
        GdipDeletePen(borderPen);
    }

    GpFontFamily *fam = CreateUiFontFamily();
    GpFont *fontTitle = NULL, *fontPct = NULL, *fontBtn = NULL, *fontSub = NULL;
    if (fam) {
        GdipCreateFont(fam, ScaleF(13.5f), GP_FONT_STYLE_REGULAR, GP_UNIT_PIXEL, &fontTitle);
        GdipCreateFont(fam, ScaleF(14.5f), GP_FONT_STYLE_BOLD,    GP_UNIT_PIXEL, &fontPct);
        GdipCreateFont(fam, ScaleF(12.0f), GP_FONT_STYLE_REGULAR, GP_UNIT_PIXEL, &fontBtn);
        GdipCreateFont(fam, ScaleF(12.5f), GP_FONT_STYLE_REGULAR, GP_UNIT_PIXEL, &fontSub);
    }

    GpSolidFill *brPrimary = NULL, *brSecondary = NULL, *brAccent = NULL, *brTrack = NULL;
    GdipCreateSolidFill(g_theme.TextPrimary,   &brPrimary);
    GdipCreateSolidFill(g_theme.TextSecondary, &brSecondary);
    GdipCreateSolidFill(g_theme.Accent,        &brAccent);
    GdipCreateSolidFill(g_theme.Track,         &brTrack);

    GpStringFormat *sfLeft = NULL, *sfRight = NULL, *sfCenter = NULL;
    GdipCreateStringFormat(0, 0, &sfLeft);
    GdipCreateStringFormat(0, 0, &sfRight);
    GdipCreateStringFormat(0, 0, &sfCenter);
    if (sfLeft)   { GdipSetStringFormatAlign(sfLeft, GP_STRING_ALIGN_NEAR);   GdipSetStringFormatLineAlign(sfLeft, GP_STRING_ALIGN_CENTER); }
    if (sfRight)  { GdipSetStringFormatAlign(sfRight, GP_STRING_ALIGN_FAR);   GdipSetStringFormatLineAlign(sfRight, GP_STRING_ALIGN_CENTER); }
    if (sfCenter) { GdipSetStringFormatAlign(sfCenter, GP_STRING_ALIGN_CENTER); GdipSetStringFormatLineAlign(sfCenter, GP_STRING_ALIGN_CENTER); }

    /* Row 1: Header (sun glyph + "Brightness" | bold "XX%") */
    float innerPadX = ScaleF(20.0f);
    float hdrY = pad + ScaleF(14.0f);
    float hdrH = ScaleF(24.0f);
    DrawSunGlyph(g, pad + innerPadX + ScaleF(8.0f), hdrY + hdrH * 0.5f, ScaleF(16.0f), g_theme.TextPrimary, ScaleF(1.45f));

    if (fontTitle && brPrimary && sfLeft) {
        J6P_RECTF rTitle = { pad + innerPadX + ScaleF(24.0f), hdrY, ScaleF(180.0f), hdrH };
        GdipDrawString(g, L"Brightness", -1, fontTitle, &rTitle, sfLeft, brPrimary);
    }
    if (fontPct && brPrimary && sfRight) {
        WCHAR pctText[16];
        if (g_driverAvailable)
            wsprintfW(pctText, L"%u%%", g_percent);
        else
            lstrcpyW(pctText, L"--");
        J6P_RECTF rPct = { pad + cardW - innerPadX - ScaleF(80.0f), hdrY, ScaleF(80.0f), hdrH };
        GdipDrawString(g, pctText, -1, fontPct, &rPct, sfRight, brPrimary);
    }

    /* Row 2: Touch slider or graceful unavailable notice */
    float trackL = 0.0f, trackR = 0.0f, trackCy = 0.0f;
    GetSliderGeometry(NULL, &trackL, &trackR, &trackCy);
    float trackH = ScaleF(4.0f);
    float trackW = trackR - trackL;

    if (!g_driverAvailable) {
        if (fontSub && brSecondary && sfLeft) {
            J6P_RECTF rMsg = { trackL, trackCy - ScaleF(12.0f), trackW, ScaleF(24.0f) };
            GdipDrawString(g, L"Backlight driver unavailable", -1, fontSub, &rMsg, sfLeft, brSecondary);
        }
    } else {
        GpPath *bgTrack = NULL;
        if (brTrack && GdipCreatePath(GP_FILL_MODE_ALTERNATE, &bgTrack) == GP_OK && bgTrack) {
            AddRoundedRectPath(bgTrack, trackL, trackCy - trackH * 0.5f, trackW, trackH, trackH * 0.5f);
            GdipFillPath(g, brTrack, bgTrack);
            GdipDeletePath(bgTrack);
        }

        float thumbOuterD = ScaleF(20.0f);
        float thumbR = thumbOuterD * 0.5f;
        float frac = ((float)g_percent - 5.0f) / 95.0f;
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        float thumbCx = (trackL + thumbR) + frac * (trackW - thumbOuterD);

        GpPath *fillTrack = NULL;
        float fillW = thumbCx - trackL;
        if (brAccent && fillW > trackH && GdipCreatePath(GP_FILL_MODE_ALTERNATE, &fillTrack) == GP_OK && fillTrack) {
            AddRoundedRectPath(fillTrack, trackL, trackCy - trackH * 0.5f, fillW, trackH, trackH * 0.5f);
            GdipFillPath(g, brAccent, fillTrack);
            GdipDeletePath(fillTrack);
        }

        GpSolidFill *brThumbOuter = NULL;
        if (GdipCreateSolidFill(g_theme.ThumbOuter, &brThumbOuter) == GP_OK && brThumbOuter) {
            GdipFillEllipse(g, brThumbOuter, thumbCx - thumbR, trackCy - thumbR, thumbOuterD, thumbOuterD);
            GdipDeleteBrush(brThumbOuter);
        }
        GpPen *ringPen = NULL;
        if (GdipCreatePen1(g_theme.ThumbRing, 1.0f, GP_UNIT_PIXEL, &ringPen) == GP_OK && ringPen) {
            GdipDrawEllipse(g, ringPen, thumbCx - thumbR, trackCy - thumbR, thumbOuterD, thumbOuterD);
            GdipDeletePen(ringPen);
        }

        float coreD = (g_dragging || g_thumbHover) ? ScaleF(12.0f) : ScaleF(10.0f);
        float coreR = coreD * 0.5f;
        if (brAccent)
            GdipFillEllipse(g, brAccent, thumbCx - coreR, trackCy - coreR, coreD, coreD);
    }

    /* Row 3: 4 minimal preset pills (15%, 40%, 75%, 100%) */
    for (int i = 0; i < 4; ++i) {
        RECT pr;
        GetPresetRect(i, &pr);
        float px = (float)pr.left;
        float py = (float)pr.top;
        float pw = (float)(pr.right - pr.left);
        float ph = (float)(pr.bottom - pr.top);
        float rad = ScaleF(6.0f);

        BOOL active = (g_driverAvailable && g_percent == kPresets[i]);
        UINT32 fillCol = active ? g_theme.AccentHover
                                : ((g_presetHover == i && g_driverAvailable) ? g_theme.PresetHover : g_theme.PresetBg);
        GpPath *pill = NULL;
        if (GdipCreatePath(GP_FILL_MODE_ALTERNATE, &pill) == GP_OK && pill) {
            AddRoundedRectPath(pill, px, py, pw, ph, rad);
            GpSolidFill *brPill = NULL;
            if (GdipCreateSolidFill(fillCol, &brPill) == GP_OK && brPill) {
                GdipFillPath(g, brPill, pill);
                GdipDeleteBrush(brPill);
            }
            if (active) {
                GpPen *pBorder = NULL;
                if (GdipCreatePen1(g_theme.Accent, 1.0f, GP_UNIT_PIXEL, &pBorder) == GP_OK && pBorder) {
                    GdipDrawPath(g, pBorder, pill);
                    GdipDeletePen(pBorder);
                }
            }
            GdipDeletePath(pill);
        }

        if (fontBtn && sfCenter) {
            WCHAR label[16];
            wsprintfW(label, L"%u%%", kPresets[i]);
            J6P_RECTF rLbl = { px, py, pw, ph };
            GpBrush *txtBr = g_driverAvailable ? (GpBrush *)brPrimary : (GpBrush *)brSecondary;
            if (txtBr)
                GdipDrawString(g, label, -1, fontBtn, &rLbl, sfCenter, txtBr);
        }
    }

    if (sfCenter)    GdipDeleteStringFormat(sfCenter);
    if (sfRight)     GdipDeleteStringFormat(sfRight);
    if (sfLeft)      GdipDeleteStringFormat(sfLeft);
    if (brTrack)     GdipDeleteBrush(brTrack);
    if (brAccent)    GdipDeleteBrush(brAccent);
    if (brSecondary) GdipDeleteBrush(brSecondary);
    if (brPrimary)   GdipDeleteBrush(brPrimary);
    if (fontSub)     GdipDeleteFont(fontSub);
    if (fontBtn)     GdipDeleteFont(fontBtn);
    if (fontPct)     GdipDeleteFont(fontPct);
    if (fontTitle)   GdipDeleteFont(fontTitle);
    if (fam)         GdipDeleteFontFamily(fam);
    GdipDeleteGraphics(g);
}

static void PresentStaticFrame(void)
{
    if (!g_hFlyout || !g_dibBits || !g_cardBits || g_surfW <= 0 || g_surfH <= 0)
        return;
    memcpy(g_dibBits, g_cardBits, (SIZE_T)g_surfW * (SIZE_T)g_surfH * 4U);

    POINT ptDst = { g_targetWinX, g_targetWinY };
    SIZE  sz = { g_surfW, g_surfH };
    POINT ptSrc = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_hFlyout, NULL, &ptDst, &sz, g_dibDc, &ptSrc, 0, &bf, ULW_ALPHA);
}

static void PresentAnimatedFrame(float scale, int slideOffsetY, BYTE alpha)
{
    if (!g_hFlyout || !g_dibGdipBmp || !g_cachedCardBmp || g_surfW <= 0 || g_surfH <= 0)
        return;

    GpGraphics *g = NULL;
    if (GdipGetImageGraphicsContext((GpImage *)g_dibGdipBmp, &g) == GP_OK && g) {
        GdipSetCompositingMode(g, GP_COMP_SRC_COPY);
        GdipGraphicsClear(g, 0x00000000U);
        GdipSetCompositingMode(g, GP_COMP_SRC_OVER);
        GdipSetInterpolationMode(g, GP_INTERP_HIGH_QUALITY_BILINEAR);
        GdipSetSmoothingMode(g, GP_SMOOTHING_ANTIALIAS);
        GdipSetPixelOffsetMode(g, GP_PIXEL_OFFSET_HALF);

        /* Anchor zoom at bottom-center of visible card */
        float pad = (float)ScalePx(SHADOW_PAD_LOGICAL);
        float cardH = (float)ScalePx(CARD_LOGICAL_H);
        float pivotX = (float)g_surfW * 0.5f;
        float pivotY = pad + cardH;

        float dstW = (float)g_surfW * scale;
        float dstH = (float)g_surfH * scale;
        float dstX = pivotX - pivotX * scale;
        float dstY = pivotY - pivotY * scale;

        GdipDrawImageRect(g, (GpImage *)g_cachedCardBmp, dstX, dstY, dstW, dstH);
        GdipDeleteGraphics(g);
    }

    POINT ptDst = { g_targetWinX, g_targetWinY + slideOffsetY };
    SIZE  sz = { g_surfW, g_surfH };
    POINT ptSrc = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_hFlyout, NULL, &ptDst, &sz, g_dibDc, &ptSrc, 0, &bf, ULW_ALPHA);
}

static void RedrawFlyoutStatic(void)
{
    if (!g_hFlyout || g_animState == ANIM_HIDDEN)
        return;
    RenderCardToCache();
    if (g_animState == ANIM_OPEN)
        PresentStaticFrame();
}

/* ------------------------------------------------------------------------- */
/* Flyout positioning & Fluent animations                                    */
/* ------------------------------------------------------------------------- */
static void ComputeFlyoutTargetPos(HWND hwnd)
{
    POINT anchor;
    RECT iconRc;
    BOOL gotRect = FALSE;

    NOTIFYICONIDENTIFIER nii;
    ZeroMemory(&nii, sizeof(nii));
    nii.cbSize = sizeof(nii);
    nii.hWnd = g_hMsgWnd;
    nii.uID = ID_TRAY_ICON;
    if (SUCCEEDED(Shell_NotifyIconGetRect(&nii, &iconRc))) {
        anchor.x = (iconRc.left + iconRc.right) / 2;
        anchor.y = (iconRc.top + iconRc.bottom) / 2;
        gotRect = TRUE;
    } else {
        GetCursorPos(&anchor);
    }

    HMONITOR hMon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(hMon, &mi);

    g_dpi = GetWindowDpiSafe(hwnd);
    int pad = ScalePx(SHADOW_PAD_LOGICAL);
    int cardW = ScalePx(CARD_LOGICAL_W);
    int cardH = ScalePx(CARD_LOGICAL_H);
    int margin = ScalePx(TRAY_MARGIN_LOGICAL);

    int cardX = gotRect ? (anchor.x - cardW / 2) : (mi.rcWork.right - cardW - margin);
    int cardY = mi.rcWork.bottom - cardH - margin;

    if (cardX + cardW > mi.rcWork.right - margin) cardX = mi.rcWork.right - cardW - margin;
    if (cardX < mi.rcWork.left + margin)          cardX = mi.rcWork.left + margin;
    if (cardY + cardH > mi.rcWork.bottom - margin) cardY = mi.rcWork.bottom - cardH - margin;
    if (cardY < mi.rcWork.top + margin)           cardY = mi.rcWork.top + margin;

    g_targetWinX = cardX - pad;
    g_targetWinY = cardY - pad;
}

static void StartOpenAnimation(BOOL reversing)
{
    if (!g_hFlyout)
        return;

    if (reversing) {
        /* Seamlessly reverse from current openness: e = 1 - (1 - t)^3 */
        float clamped = g_animOpenness;
        if (clamped < 0.0f) clamped = 0.0f;
        if (clamped > 1.0f) clamped = 1.0f;
        g_animStartT = 1.0f - Cbrt01(1.0f - clamped);
    } else {
        RefreshThemeFromRegistry();
        (void)QueryDriverBrightness();
        UpdateTrayTooltipAndIcon(FALSE, TRUE);
        ComputeFlyoutTargetPos(g_hFlyout);
        g_animStartT = 0.0f;
        g_animOpenness = 0.0f;
    }

    RenderCardToCache();
    g_animState = ANIM_OPENING;
    g_animStartTick = GetTickCount64();

    float e = g_animOpenness;
    float scale = 0.92f + 0.08f * e;
    int slide = (int)((1.0f - e) * (float)ScalePx(14) + 0.5f);
    BYTE alpha = (BYTE)(e * 255.0f + 0.5f);
    PresentAnimatedFrame(scale, slide, alpha);

    ShowWindow(g_hFlyout, SW_SHOW);
    SetForegroundWindow(g_hFlyout);
    SetFocus(g_hFlyout);
    SetTimer(g_hFlyout, TIMER_ANIM, ANIM_TICK_MS, NULL);
}

static void StartCloseAnimation(void)
{
    if (!g_hFlyout || g_animState == ANIM_HIDDEN || g_animState == ANIM_CLOSING)
        return;

    if (g_dragging) {
        g_dragging = FALSE;
        ReleaseCapture();
        (void)SendSetPercent(g_percent, TRUE);
        ScheduleSaveLastPercent();
    }
    g_thumbHover = FALSE;
    g_presetHover = -1;
    RenderCardToCache();

    /* Seamlessly start closing from current openness: e = t^3, openness = 1 - e */
    float clamped = g_animOpenness;
    if (clamped < 0.0f) clamped = 0.0f;
    if (clamped > 1.0f) clamped = 1.0f;
    g_animStartT = Cbrt01(1.0f - clamped);
    g_animState = ANIM_CLOSING;
    g_animStartTick = GetTickCount64();
    SetTimer(g_hFlyout, TIMER_ANIM, ANIM_TICK_MS, NULL);
}

static void StepAnimation(void)
{
    ULONGLONG now = GetTickCount64();
    float elapsed = (float)(now - g_animStartTick);

    if (g_animState == ANIM_OPENING) {
        float t = g_animStartT + (elapsed / ANIM_OPEN_MS);
        if (t >= 1.0f) {
            KillTimer(g_hFlyout, TIMER_ANIM);
            g_animOpenness = 1.0f;
            g_animState = ANIM_OPEN;
            PresentStaticFrame();
            return;
        }
        float inv = 1.0f - t;
        float e = 1.0f - inv * inv * inv; /* Cubic Ease-Out */
        g_animOpenness = e;
        float scale = 0.92f + 0.08f * e;
        int slide = (int)((1.0f - e) * (float)ScalePx(14) + 0.5f);
        BYTE alpha = (BYTE)(e * 255.0f + 0.5f);
        PresentAnimatedFrame(scale, slide, alpha);
    } else if (g_animState == ANIM_CLOSING) {
        float t = g_animStartT + (elapsed / ANIM_CLOSE_MS);
        if (t >= 1.0f) {
            KillTimer(g_hFlyout, TIMER_ANIM);
            g_animOpenness = 0.0f;
            g_animState = ANIM_HIDDEN;
            ShowWindow(g_hFlyout, SW_HIDE);
            return;
        }
        float e = t * t * t; /* Cubic Ease-In */
        float open = 1.0f - e;
        g_animOpenness = open;
        float scale = 1.0f - 0.07f * e; /* 1.00 -> 0.93 */
        int slide = (int)(e * (float)ScalePx(12) + 0.5f);
        BYTE alpha = (BYTE)(open * 255.0f + 0.5f);
        PresentAnimatedFrame(scale, slide, alpha);
    } else {
        KillTimer(g_hFlyout, TIMER_ANIM);
    }
}

static void ApplyNewPercent(UINT32 newPct, BOOL forceFlush)
{
    g_percent = ClampPercent((int)newPct);
    (void)SendSetPercent(g_percent, forceFlush);
    UpdateTrayTooltipAndIcon(FALSE, FALSE);
    if (forceFlush)
        ScheduleSaveLastPercent();
    RedrawFlyoutStatic();
}

/* ------------------------------------------------------------------------- */
/* Window procedures                                                         */
/* ------------------------------------------------------------------------- */
static void ShowContextMenu(void)
{
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;
    AppendMenuW(hMenu, MF_STRING, IDM_REFRESH, L"Refresh");
    AppendMenuW(hMenu, MF_STRING | (IsAutostartEnabled() ? MF_CHECKED : 0), IDM_AUTOSTART, L"Start with Windows");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_EXIT, L"Exit");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hMsgWnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, g_hMsgWnd, NULL);
    PostMessageW(g_hMsgWnd, WM_NULL, 0, 0);
    DestroyMenu(hMenu);
}

static LRESULT CALLBACK FlyoutWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_TIMER:
        if (wParam == TIMER_ANIM) {
            StepAnimation();
            return 0;
        }
        break;

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && (g_animState == ANIM_OPEN || g_animState == ANIM_OPENING)) {
            g_lastDeactivateTick = GetTickCount64();
            StartCloseAnimation();
        }
        return 0;

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            g_lastDeactivateTick = GetTickCount64();
            StartCloseAnimation();
            return 0;
        }
        if (g_driverAvailable) {
            if (wParam == VK_LEFT || wParam == VK_DOWN) {
                ApplyNewPercent(ClampPercent((int)g_percent - 5), TRUE);
                return 0;
            }
            if (wParam == VK_RIGHT || wParam == VK_UP) {
                ApplyNewPercent(ClampPercent((int)g_percent + 5), TRUE);
                return 0;
            }
        }
        break;

    case WM_MOUSEWHEEL:
        if (g_driverAvailable) {
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta > 0)
                ApplyNewPercent(ClampPercent((int)g_percent + 5), TRUE);
            else if (delta < 0)
                ApplyNewPercent(ClampPercent((int)g_percent - 5), TRUE);
            return 0;
        }
        break;

    case WM_LBUTTONDOWN: {
        int x = (int)(short)LOWORD(lParam);
        int y = (int)(short)HIWORD(lParam);
        POINT pt = { x, y };
        if (!g_driverAvailable || g_animState == ANIM_CLOSING)
            return 0;

        RECT sliderRc;
        GetSliderGeometry(&sliderRc, NULL, NULL, NULL);
        if (PtInRect(&sliderRc, pt)) {
            SetCapture(hwnd);
            g_dragging = TRUE;
            g_thumbHover = TRUE;
            ApplyNewPercent(PercentFromX(x), FALSE);
            return 0;
        }

        for (int i = 0; i < 4; ++i) {
            RECT pr;
            GetPresetRect(i, &pr);
            if (PtInRect(&pr, pt)) {
                ApplyNewPercent(kPresets[i], TRUE);
                return 0;
            }
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        int x = (int)(short)LOWORD(lParam);
        int y = (int)(short)HIWORD(lParam);
        POINT pt = { x, y };

        if (!g_trackingMouseLeave) {
            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            tme.dwHoverTime = 0;
            if (TrackMouseEvent(&tme))
                g_trackingMouseLeave = TRUE;
        }

        if (g_dragging) {
            ApplyNewPercent(PercentFromX(x), FALSE);
            return 0;
        }

        RECT sliderRc;
        GetSliderGeometry(&sliderRc, NULL, NULL, NULL);
        BOOL newThumbHover = (g_driverAvailable && PtInRect(&sliderRc, pt));
        int newPresetHover = -1;
        if (g_driverAvailable) {
            for (int i = 0; i < 4; ++i) {
                RECT pr;
                GetPresetRect(i, &pr);
                if (PtInRect(&pr, pt)) {
                    newPresetHover = i;
                    break;
                }
            }
        }
        if (newThumbHover != g_thumbHover || newPresetHover != g_presetHover) {
            g_thumbHover = newThumbHover;
            g_presetHover = newPresetHover;
            RedrawFlyoutStatic();
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        g_trackingMouseLeave = FALSE;
        if (!g_dragging && (g_thumbHover || g_presetHover != -1)) {
            g_thumbHover = FALSE;
            g_presetHover = -1;
            RedrawFlyoutStatic();
        }
        return 0;

    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (g_dragging) {
            g_dragging = FALSE;
            if (msg == WM_LBUTTONUP) {
                g_percent = PercentFromX((int)(short)LOWORD(lParam));
                ReleaseCapture();
            }
            (void)SendSetPercent(g_percent, TRUE);
            UpdateTrayTooltipAndIcon(FALSE, FALSE);
            ScheduleSaveLastPercent();
            RedrawFlyoutStatic();
        }
        return 0;

    case WM_DPICHANGED: {
        g_dpi = HIWORD(wParam);
        const RECT *suggested = (const RECT *)lParam;
        if (suggested) {
            g_targetWinX = suggested->left;
            g_targetWinY = suggested->top;
        }
        if (g_animState != ANIM_HIDDEN)
            RedrawFlyoutStatic();
        return 0;
    }

    case WM_SETTINGCHANGE:
        if (lParam && lstrcmpiW((LPCWSTR)lParam, L"ImmersiveColorSet") == 0) {
            RefreshThemeFromRegistry();
            UpdateTrayTooltipAndIcon(FALSE, TRUE);
            if (g_animState != ANIM_HIDDEN)
                RedrawFlyoutStatic();
        }
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK MsgWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (g_uTaskbarCreated && msg == g_uTaskbarCreated) {
        UpdateTrayTooltipAndIcon(TRUE, TRUE);
        return 0;
    }

    switch (msg) {
    case WM_APP_TRAY:
        switch (LOWORD(lParam)) {
        case WM_LBUTTONUP: {
            ULONGLONG now = GetTickCount64();
            if (g_animState == ANIM_OPEN || g_animState == ANIM_OPENING) {
                StartCloseAnimation();
            } else if (g_animState == ANIM_CLOSING) {
                if ((now - g_lastDeactivateTick) >= TOGGLE_DEBOUNCE_MS)
                    StartOpenAnimation(TRUE);
            } else {
                if ((now - g_lastDeactivateTick) >= TOGGLE_DEBOUNCE_MS)
                    StartOpenAnimation(FALSE);
            }
            return 0;
        }
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            ShowContextMenu();
            return 0;
        default:
            return 0;
        }

    case WM_APP_SHOW_FLYOUT:
        if (g_animState == ANIM_CLOSING)
            StartOpenAnimation(TRUE);
        else if (g_animState == ANIM_HIDDEN)
            StartOpenAnimation(FALSE);
        return 0;

    case WM_TIMER:
        if (wParam == TIMER_SAVE_REG) {
            FlushSaveLastPercent();
            return 0;
        }
        break;

    case WM_SETTINGCHANGE:
        if (lParam && lstrcmpiW((LPCWSTR)lParam, L"ImmersiveColorSet") == 0) {
            RefreshThemeFromRegistry();
            UpdateTrayTooltipAndIcon(FALSE, TRUE);
            if (g_animState != ANIM_HIDDEN)
                RedrawFlyoutStatic();
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDM_REFRESH:
            (void)QueryDriverBrightness();
            UpdateTrayTooltipAndIcon(FALSE, FALSE);
            if (g_animState != ANIM_HIDDEN)
                RedrawFlyoutStatic();
            return 0;
        case IDM_AUTOSTART:
            SetAutostartEnabled(!IsAutostartEnabled());
            return 0;
        case IDM_EXIT:
            FlushSaveLastPercent();
            DestroyWindow(hwnd);
            return 0;
        }
        break;

    case WM_DESTROY:
        FlushSaveLastPercent();
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ------------------------------------------------------------------------- */
/* Entry point                                                               */
/* ------------------------------------------------------------------------- */
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nCmdShow)
{
    (void)hPrevInstance;
    (void)nCmdShow;

    /* Per-monitor V2 DPI awareness */
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        PFN_SetProcessDpiAwarenessContext pSetDpi =
            (PFN_SetProcessDpiAwarenessContext)(void *)GetProcAddress(hUser32, "SetProcessDpiAwarenessContext");
        if (pSetDpi)
            pSetDpi((HANDLE)(intptr_t)-4); /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
        g_pGetDpiForWindow =
            (PFN_GetDpiForWindow)(void *)GetProcAddress(hUser32, "GetDpiForWindow");
    }

    /* Single-instance mutex */
    HANDLE hMutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(MSG_WND_CLASS, NULL);
        if (existing)
            PostMessageW(existing, WM_APP_SHOW_FLYOUT, 0, 0);
        CloseHandle(hMutex);
        return 0;
    }

    /* Start GDI+ */
    J6P_GDIP_STARTUP_INPUT gdipIn;
    ZeroMemory(&gdipIn, sizeof(gdipIn));
    gdipIn.GdiplusVersion = 1;
    if (GdiplusStartup(&g_gdipToken, &gdipIn, NULL) != GP_OK) {
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    g_uTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    RefreshThemeFromRegistry();

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MsgWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = MSG_WND_CLASS;
    if (!RegisterClassExW(&wc))
        goto cleanup;

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = FlyoutWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = FLYOUT_WND_CLASS;
    if (!RegisterClassExW(&wc))
        goto cleanup;

    g_hMsgWnd = CreateWindowExW(
        0, MSG_WND_CLASS, L"J6pBrightnessTrayMsg",
        WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    if (!g_hMsgWnd)
        goto cleanup;

    g_dpi = GetWindowDpiSafe(g_hMsgWnd);
    g_hFlyout = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        FLYOUT_WND_CLASS,
        L"Brightness",
        WS_POPUP | WS_CLIPSIBLINGS,
        0, 0, ScalePx(WIN_LOGICAL_W), ScalePx(WIN_LOGICAL_H),
        g_hMsgWnd, NULL, hInstance, NULL);
    if (!g_hFlyout)
        goto cleanup;

    /* Query live brightness from driver; optionally restore LastPercent */
    BOOL noRestore = (lpCmdLine && wcsstr(lpCmdLine, L"--no-restore") != NULL);
    (void)QueryDriverBrightness();
    if (!noRestore && g_driverAvailable) {
        DWORD savedPct = 0;
        if (ReadRegDword(HKEY_CURRENT_USER, REG_APP_KEY, REG_LAST_PCT_VALUE, &savedPct) &&
            savedPct >= J6P_BL_PCT_MIN && savedPct <= J6P_BL_PCT_MAX) {
            g_percent = savedPct;
            (void)SendSetPercent(g_percent, TRUE);
        }
    }

    UpdateTrayTooltipAndIcon(TRUE, TRUE);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

cleanup:
    FlushSaveLastPercent();
    RemoveTrayIcon();
    FreeSurfaces();
    if (g_hFlyout) DestroyWindow(g_hFlyout);
    if (g_hMsgWnd) DestroyWindow(g_hMsgWnd);
    if (g_gdipToken) GdiplusShutdown(g_gdipToken);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
