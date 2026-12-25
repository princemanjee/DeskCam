#include "app/about.h"

#include "app/ids.h"
#include "core/about.h"
#include "version.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <string>

namespace deskcam {

namespace {
// Layout in 96-dpi pixels.
constexpr int kWidth = 420, kMargin = 24, kIcon = 48, kGap = 16, kButtonWidth = 100, kButtonHeight = 32, kFooterMargin = 16;

struct Colours {
    COLORREF text, quiet, link, back, footer;
};
constexpr Colours kLight{ RGB(26, 26, 26), RGB(93, 93, 93), RGB(0, 62, 146), RGB(255, 255, 255), RGB(243, 243, 243) };
constexpr Colours kDark{ RGB(255, 255, 255), RGB(200, 200, 200), RGB(153, 235, 255), RGB(43, 43, 43), RGB(32, 32, 32) };

struct About {
    HWND window = nullptr;
    HFONT font = nullptr, nameFont = nullptr;
    HICON icon = nullptr;
    HBRUSH back = nullptr, footer = nullptr;
    Colours colours = kLight;
    int dpi = 96;
    int footerTop = 0;

    int Px(int v) const { return MulDiv(v, dpi, 96); }
    HWND Item(int id) const { return GetDlgItem(window, id); }
};
About g_about; // Its window is null while the dialog is closed.

std::wstring Wide(const char* ascii) { return std::wstring(ascii, ascii + strlen(ascii)); }

bool HighContrast()
{
    HIGHCONTRASTW contrast{ sizeof(contrast) };
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) && (contrast.dwFlags & HCF_HIGHCONTRASTON);
}

bool SystemIsDark()
{
    DWORD light = 1, bytes = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
        RRF_RT_REG_DWORD, nullptr, &light, &bytes);
    return !light;
}

// Light, dark, or the person's own contrast theme. Called again when that changes.
void TakeColours(About& a)
{
    const bool contrast = HighContrast();
    const BOOL dark = !contrast && SystemIsDark();
    a.colours = dark ? kDark : kLight;
    if (contrast) {
        const COLORREF text = GetSysColor(COLOR_WINDOWTEXT), back = GetSysColor(COLOR_WINDOW);
        a.colours = { text, text, GetSysColor(COLOR_HOTLIGHT), back, back };
    }
    DeleteObject(a.back);
    DeleteObject(a.footer);
    a.back = CreateSolidBrush(a.colours.back);
    a.footer = CreateSolidBrush(a.colours.footer);
    DwmSetWindowAttribute(a.window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    SetWindowTheme(a.Item(IDCANCEL), dark ? L"DarkMode_Explorer" : nullptr, nullptr);
    RedrawWindow(a.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

// Sets the fonts, puts everything in its place and returns the size of the window.
// The system's font also has the text size that the person chose in Windows, so the heights are measured.
SIZE Arrange(About& a)
{
    NONCLIENTMETRICSW metrics{ sizeof(metrics) };
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, a.dpi);
    LOGFONTW name = metrics.lfMessageFont;
    name.lfHeight = MulDiv(name.lfHeight, 5, 3);
    name.lfWeight = FW_SEMIBOLD;
    const HFONT oldFont = a.font, oldNameFont = a.nameFont;
    a.font = CreateFontIndirectW(&metrics.lfMessageFont);
    a.nameFont = CreateFontIndirectW(&name);
    for (int id : { IDC_ABOUT_VERSION, IDC_ABOUT_TEXT, IDC_ABOUT_LINK, IDCANCEL })
        SendMessageW(a.Item(id), WM_SETFONT, reinterpret_cast<WPARAM>(a.font), FALSE);
    SendMessageW(a.Item(IDC_ABOUT_NAME), WM_SETFONT, reinterpret_cast<WPARAM>(a.nameFont), FALSE);
    DeleteObject(oldFont);
    DeleteObject(oldNameFont);
    if (a.icon) DestroyIcon(a.icon);
    a.icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_DESKCAM), IMAGE_ICON,
        a.Px(kIcon), a.Px(kIcon), LR_DEFAULTCOLOR));

    const auto place = [&](int id, int x, int y, int w, int h) {
        SetWindowPos(a.Item(id), nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        return y + h;
    };
    const auto height = [&](int id, HFONT font, int width) {
        wchar_t text[512];
        GetDlgItemTextW(a.window, id, text, ARRAYSIZE(text));
        HDC dc = GetDC(a.window);
        const auto before = SelectObject(dc, font);
        RECT r{ 0, 0, width, 0 };
        DrawTextW(dc, text, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, before);
        ReleaseDC(a.window, dc);
        return int(r.bottom);
    };

    const int left = a.Px(kMargin), wide = a.Px(kWidth - kMargin * 2);
    const int beside = left + a.Px(kIcon + kGap), narrow = left + wide - beside;
    const int nameHeight = height(IDC_ABOUT_NAME, a.nameFont, narrow), versionHeight = height(IDC_ABOUT_VERSION, a.font, narrow);
    int y = a.Px(kMargin) + std::max(0, (a.Px(kIcon) - nameHeight - versionHeight) / 2);
    y = place(IDC_ABOUT_NAME, beside, y, narrow, nameHeight);
    y = place(IDC_ABOUT_VERSION, beside, y, narrow, versionHeight);
    y = std::max(y, a.Px(kMargin + kIcon)) + a.Px(kGap);
    y = place(IDC_ABOUT_TEXT, left, y, wide, height(IDC_ABOUT_TEXT, a.font, wide)) + a.Px(kGap);
    SIZE link{};
    SendMessageW(a.Item(IDC_ABOUT_LINK), LM_GETIDEALSIZE, wide, reinterpret_cast<LPARAM>(&link));
    a.footerTop = place(IDC_ABOUT_LINK, left, y, link.cx, link.cy) + a.Px(kMargin);
    const int button = std::max(a.Px(kButtonHeight), versionHeight + a.Px(12));
    const int bottom = place(IDCANCEL, left + wide - a.Px(kButtonWidth), a.footerTop + a.Px(kFooterMargin), a.Px(kButtonWidth), button)
        + a.Px(kFooterMargin);

    RECT r{ 0, 0, a.Px(kWidth), bottom };
    AdjustWindowRectExForDpi(&r, DWORD(GetWindowLongPtrW(a.window, GWL_STYLE)), FALSE, DWORD(GetWindowLongPtrW(a.window, GWL_EXSTYLE)), a.dpi);
    return { r.right - r.left, r.bottom - r.top };
}

void OpenPage(HWND window)
{
    const std::wstring page = Wide(kAboutPage);
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open", page.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        MessageBoxW(window, (L"Windows could not open the page. Its address is:\n\n" + page).c_str(), L"DeskCam", MB_OK | MB_ICONINFORMATION);
}

INT_PTR CALLBACK AboutProc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    About& a = g_about;
    switch (message) {
    case WM_INITDIALOG: {
        a.window = window;
        SetDialogDpiChangeBehavior(window, DDC_DISABLE_ALL, DDC_DISABLE_ALL); // Arrange does it.
        SetDlgItemTextW(window, IDC_ABOUT_VERSION, (L"Version " + Wide(DESKCAM_VERSION) + L" Beta").c_str());
        SetDlgItemTextW(window, IDC_ABOUT_TEXT, Wide(kAboutText).c_str());
        LITEM link{ LIF_ITEMINDEX | LIF_STATE }; // Its colour then comes from WM_CTLCOLORSTATIC.
        link.state = link.stateMask = LIS_DEFAULTCOLORS;
        SendDlgItemMessageW(window, IDC_ABOUT_LINK, LM_SETITEM, 0, reinterpret_cast<LPARAM>(&link));
        const auto icon = reinterpret_cast<LPARAM>(LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_DESKCAM)));
        SendMessageW(window, WM_SETICON, ICON_BIG, icon);
        SendMessageW(window, WM_SETICON, ICON_SMALL, icon);
        TakeColours(a);
        SetFocus(a.Item(IDCANCEL));
        return FALSE; // The focus is set.
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL) DestroyWindow(window);
        return TRUE;
    case WM_NOTIFY: {
        const auto note = reinterpret_cast<const NMHDR*>(lp);
        if (note->idFrom == IDC_ABOUT_LINK && (note->code == NM_CLICK || note->code == NM_RETURN)) OpenPage(window);
        return TRUE;
    }
    case WM_CTLCOLORSTATIC: {
        const int id = GetDlgCtrlID(reinterpret_cast<HWND>(lp));
        const auto dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, id == IDC_ABOUT_LINK ? a.colours.link : id == IDC_ABOUT_VERSION ? a.colours.quiet : a.colours.text);
        SetBkColor(dc, a.colours.back);
        return reinterpret_cast<INT_PTR>(a.back);
    }
    case WM_CTLCOLORBTN: // Around the round corners of the button.
        return reinterpret_cast<INT_PTR>(a.footer);
    case WM_ERASEBKGND: {
        const auto dc = reinterpret_cast<HDC>(wp);
        RECT r;
        GetClientRect(window, &r);
        const RECT footer{ 0, a.footerTop, r.right, r.bottom };
        FillRect(dc, &r, a.back);
        FillRect(dc, &footer, a.footer);
        DrawIconEx(dc, a.Px(kMargin), a.Px(kMargin), a.icon, a.Px(kIcon), a.Px(kIcon), 0, nullptr, DI_NORMAL);
        SetWindowLongPtrW(window, DWLP_MSGRESULT, 1);
        return TRUE;
    }
    case WM_DPICHANGED: {
        a.dpi = HIWORD(wp);
        const SIZE size = Arrange(a);
        const auto at = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(window, nullptr, at->left, at->top, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
        TakeColours(a);
        return TRUE;
    }
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE: {
        const SIZE size = Arrange(a); // The text size may be another one too.
        SetWindowPos(window, nullptr, 0, 0, size.cx, size.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        TakeColours(a);
        return TRUE;
    }
    case WM_DESTROY:
        for (HGDIOBJ object : { HGDIOBJ(a.font), HGDIOBJ(a.nameFont), HGDIOBJ(a.back), HGDIOBJ(a.footer) }) DeleteObject(object);
        if (a.icon) DestroyIcon(a.icon);
        a = {};
        return TRUE;
    }
    return FALSE;
}
}

void OpenAbout(HINSTANCE instance)
{
    if (!g_about.window) {
        const INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_LINK_CLASS };
        InitCommonControlsEx(&controls);
        if (!CreateDialogParamW(instance, MAKEINTRESOURCEW(IDD_ABOUT), nullptr, AboutProc, 0)) return;

        // On the monitor the person is working on. Moved there first, so that its dpi is known.
        POINT cursor{};
        GetCursorPos(&cursor);
        MONITORINFO monitor{ sizeof(monitor) };
        GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &monitor);
        const RECT& work = monitor.rcWork;
        SetWindowPos(g_about.window, nullptr, work.left, work.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        g_about.dpi = int(GetDpiForWindow(g_about.window));
        const SIZE size = Arrange(g_about);
        SetWindowPos(g_about.window, nullptr, work.left + (work.right - work.left - size.cx) / 2,
            work.top + (work.bottom - work.top - size.cy) / 2, size.cx, size.cy, SWP_NOZORDER);
        ShowWindow(g_about.window, SW_SHOW);
    }
    SetForegroundWindow(g_about.window);
}

void CloseAbout()
{
    if (g_about.window) DestroyWindow(g_about.window);
}

bool AboutMessage(MSG& message)
{
    return g_about.window && IsDialogMessageW(g_about.window, &message);
}

}
