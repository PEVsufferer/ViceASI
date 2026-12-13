// SPDX-License-Identifier: GPL-3.0-or-later
// ViceASI-Setup: a dark, custom-painted Win32 front end for setup_core.
// Every control is a real Win32 control (edit, buttons, list view), so the keyboard and
// screen readers keep working; only the painting is custom.
#include <Windows.h>
#include <CommCtrl.h>
#include <ShObjIdl.h>
#include <Uxtheme.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
namespace Gdiplus {
using std::max;
using std::min;
}  // GDI+ headers expect the min/max macros that NOMINMAX turns off
#include <gdiplus.h>

#include <filesystem>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "setup_core.hpp"
#include "pev_identity.hpp"
#include "vicesuite.h"

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {

// ------------------------------------------------------------------ look

constexpr COLORREF Hex(unsigned v) { return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF); }

namespace col {
constexpr COLORREF bg = Hex(0x12161D), card = Hex(0x181D26), cardBorder = Hex(0x242B38),
    input = Hex(0x12161D), inputBorder = Hex(0x2A3241), button = Hex(0x222834), buttonHot = Hex(0x2B3241),
    buttonDown = Hex(0x1B2029), divider = Hex(0x222834), selected = Hex(0x1F2632), neutral = Hex(0x1C222C),
    accent = Hex(0x0EA5E9), accentHot = Hex(0x38B6F0), accentDown = Hex(0x0B8BC4), accentOff = Hex(0x1B3A4D),
    sky = Hex(0x38BDF8), badge = Hex(0x162A3A), white = Hex(0xFFFFFF), body = Hex(0xD5DBE3),
    muted = Hex(0x8B95A5), faint = Hex(0x5B6473), coral = Hex(0xF2917F),
    okFill = Hex(0x122B24), okBorder = Hex(0x1E4D3E), ok = Hex(0x34D399),
    warnFill = Hex(0x2D2412), warnBorder = Hex(0x55431C), warn = Hex(0xFBBF24),
    errFill = Hex(0x2D1619), errBorder = Hex(0x5A2229), err = Hex(0xF87171),
    switchOff = Hex(0x2A3241), switchOffHot = Hex(0x353E50), thumbOff = Hex(0x8B95A5);
}

const wchar_t kGlyphFont[] = L"Segoe MDL2 Assets";
const wchar_t kCheckGlyph[] = L"", kWarningGlyph[] = L"", kSearchGlyph[] = L"",
    kRefreshGlyph[] = L"";

// ------------------------------------------------------------------ controls

enum : int {
    kTitleLabel = 99, kPath, kBrowse, kDetect, kSeg0, kSeg1, kSeg2, kChain, kLog, kList,
    kAdd, kRemove, kRefresh, kOpenPlugins, kViewLog, kUninstall, kInstall,
};
constexpr UINT WM_SCAN_DONE = WM_APP + 1;
constexpr UINT_PTR kBannerTimer = 1, kTypingTimer = 2;

enum class Kind { Primary, Secondary, Danger, Ghost, Link, Segment, Toggle, Icon };

struct ButtonDef {
    int id;
    const wchar_t* text;  // also what a screen reader announces
    Kind kind;
    DWORD style;
};

// Creation order is tab order; the plugin list goes in after kLog.
constexpr ButtonDef kButtons[] = {
    { kBrowse, L"Browse...", Kind::Secondary, BS_PUSHBUTTON | WS_TABSTOP },
    { kDetect, L"Auto-Detect", Kind::Ghost, BS_PUSHBUTTON | WS_TABSTOP },
    { kSeg0, L"winmm.dll (Recommended)", Kind::Segment, BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP },
    { kSeg1, L"dinput8.dll", Kind::Segment, BS_AUTORADIOBUTTON },
    { kSeg2, L"version.dll", Kind::Segment, BS_AUTORADIOBUTTON },
    { kChain, L"Chain-load existing DLL (_orig.dll)", Kind::Toggle, BS_AUTOCHECKBOX | WS_GROUP | WS_TABSTOP },
    { kLog, L"Enable ViceASI.log", Kind::Toggle, BS_AUTOCHECKBOX | WS_TABSTOP },
    { kAdd, L"+ Add .asi...", Kind::Secondary, BS_PUSHBUTTON | WS_GROUP | WS_TABSTOP },
    { kRemove, L"Remove selected", Kind::Secondary, BS_PUSHBUTTON | WS_TABSTOP },
    { kRefresh, L"Refresh", Kind::Icon, BS_PUSHBUTTON | WS_TABSTOP },
    { kOpenPlugins, L"Open plugins folder", Kind::Link, BS_PUSHBUTTON | WS_TABSTOP },
    { kViewLog, L"View ViceASI.log", Kind::Link, BS_PUSHBUTTON | WS_TABSTOP },
    { kUninstall, L"Uninstall", Kind::Danger, BS_PUSHBUTTON | WS_TABSTOP },
    { kInstall, L"Install / Update", Kind::Primary, BS_PUSHBUTTON | WS_TABSTOP },
};

const wchar_t* const kProxies[] = { L"winmm.dll", L"dinput8.dll", L"version.dll" };

// ------------------------------------------------------------------ state

enum class Scan { None, Detect, Resolve };
enum class Tone { Ok, Warn, Error };

struct ScanJob {
    unsigned generation = 0;
    bool manual = false;        // the user clicked Auto-Detect
    bool showResolved = false;  // put the resolved folder in the path box
    viceasi::RuntimeInfo info;
};

struct State {
    HWND wnd = nullptr, path = nullptr, list = nullptr, lastFocus = nullptr;
    UINT dpi = 96;
    HFONT fTitle = nullptr, fBody = nullptr, fBold = nullptr, fHeading = nullptr, fCaption = nullptr,
          fGlyph = nullptr, fGlyphSmall = nullptr;
    HBRUSH inputBrush = nullptr, cardBrush = nullptr;
    Scan scan = Scan::None;
    unsigned generation = 0;  // bumped whenever the path changes; older scan results are dropped
    bool pathFocused = false;
    std::wstring typed;   // the text in the path box
    viceasi::RuntimeInfo runtime;
    std::wstring target;  // where actions apply; empty while there is none
    int proxy = 0;        // index into kProxies
    viceasi::ProxyStatus status[3];
    std::vector<viceasi::PluginInfo> plugins;
    std::wstring banner;
    Tone bannerTone = Tone::Ok;
} g;

struct Geometry {
    RECT cards[3], input, segments, list, hint, banner;
} geo;

// ------------------------------------------------------------------ small helpers

UINT Dpi(UINT actual) {
#ifdef VICEASI_FORCE_DPI  // screenshot builds only: lay out as if on a monitor at this DPI
    (void)actual;
    return VICEASI_FORCE_DPI;
#else
    return actual;
#endif
}

int Px(int dip) { return MulDiv(dip, static_cast<int>(g.dpi), 96); }
RECT Dip(int l, int t, int r, int b) { return { Px(l), Px(t), Px(r), Px(b) }; }
int Hairline() { return std::max(1, static_cast<int>(g.dpi) / 96); }
int Width(const RECT& r) { return r.right - r.left; }
int Height(const RECT& r) { return r.bottom - r.top; }
HMENU IdMenu(int id) { return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)); }
HWND Item(int id) { return GetDlgItem(g.wnd, id); }
bool Checked(int id) { return Button_GetCheck(Item(id)) == BST_CHECKED; }
void SetChecked(int id, bool on) { Button_SetCheck(Item(id), on ? BST_CHECKED : BST_UNCHECKED); }

std::wstring Lower(std::wstring text) {
    CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

bool SameText(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool IsFolder(const std::wstring& path) {
    std::error_code ec;
    return !path.empty() && fs::is_directory(path, ec);
}

std::wstring WindowText(HWND wnd) {
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(wnd)), L'\0');
    GetWindowTextW(wnd, text.data(), static_cast<int>(text.size()) + 1);
    return text;
}

std::wstring OrigName(const std::wstring& proxy) { return fs::path(proxy).stem().wstring() + L"_orig.dll"; }

std::wstring ShortVersion(std::wstring version) {  // "1.1.0.0" -> "1.1.0"
    if (std::count(version.begin(), version.end(), L'.') == 3 && version.ends_with(L".0")) {
        version.resize(version.size() - 2);
    }
    return version;
}

std::wstring DisplayName(const viceasi::PluginInfo& plugin) {
    constexpr size_t suffix = 9;  // ".disabled"
    return plugin.enabled ? plugin.fileName : plugin.fileName.substr(0, plugin.fileName.size() - suffix);
}

const wchar_t* PluginType(const std::wstring& name) {
    const std::wstring lower = Lower(name);
    if (lower.starts_with(L"vicecam")) return L"Camera Utility";
    if (lower.starts_with(L"vicemon")) return L"Telemetry Overlay";
    if (lower.starts_with(L"vimenu")) return L"Trainer Menu";
    return L"ASI Plugin";
}

// ------------------------------------------------------------------ drawing

// Paints into a memory bitmap and copies it out in one go, so nothing flickers.
class Buffer {
public:
    Buffer(HDC target, const RECT& area)
        : target_(target), area_(area), dc_(CreateCompatibleDC(target)),
          bitmap_(CreateCompatibleBitmap(target, std::max(1, Width(area)), std::max(1, Height(area)))),
          old_(SelectObject(dc_, bitmap_)) {
        SetBkMode(dc_, TRANSPARENT);
    }
    ~Buffer() {
        BitBlt(target_, area_.left, area_.top, Width(area_), Height(area_), dc_, 0, 0, SRCCOPY);
        SelectObject(dc_, old_);
        DeleteObject(bitmap_);
        DeleteDC(dc_);
    }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    HDC dc() const { return dc_; }
    RECT rect() const { return { 0, 0, Width(area_), Height(area_) }; }

private:
    HDC target_;
    RECT area_;
    HDC dc_;
    HBITMAP bitmap_;
    HGDIOBJ old_;
};

void Fill(HDC dc, const RECT& r, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

SIZE Measure(HDC dc, const std::wstring& text, HFONT font) {
    SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    return size;
}

void Label(HDC dc, const std::wstring& text, RECT r, HFONT font, COLORREF color, UINT align = DT_LEFT) {
    SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r,
              align | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}

// GDI draws the text (ClearType); GDI+ draws the shapes (anti-aliased).
struct Canvas {
    explicit Canvas(HDC dc) : gfx(dc) {
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    }
    Gdiplus::Graphics gfx;
};

Gdiplus::Color Gp(COLORREF c) { return Gdiplus::Color(GetRValue(c), GetGValue(c), GetBValue(c)); }

Gdiplus::RectF ToRectF(const RECT& r) {
    return { static_cast<float>(r.left), static_cast<float>(r.top), static_cast<float>(Width(r)),
             static_cast<float>(Height(r)) };
}

void RoundPath(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float radius) {
    const float d = std::max(1.0f, std::min({ radius * 2, r.Width, r.Height }));
    path.AddArc(r.X, r.Y, d, d, 180, 90);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    path.CloseFigure();
}

void FillRound(HDC dc, const RECT& r, int radius, COLORREF fill) {
    Canvas canvas(dc);
    Gdiplus::GraphicsPath path;
    RoundPath(path, ToRectF(r), static_cast<float>(radius));
    Gdiplus::SolidBrush brush(Gp(fill));
    canvas.gfx.FillPath(&brush, &path);
}

// A rounded panel with a crisp hairline border.
void Panel(HDC dc, RECT r, int radius, COLORREF fill, COLORREF border) {
    FillRound(dc, r, radius, border);
    const int w = Hairline();
    InflateRect(&r, -w, -w);
    FillRound(dc, r, std::max(1, radius - w), fill);
}

void Outline(HDC dc, const RECT& r, int radius, COLORREF color) {
    Canvas canvas(dc);
    const float w = static_cast<float>(Hairline());
    Gdiplus::RectF f = ToRectF(r);
    f.Inflate(-w / 2, -w / 2);
    Gdiplus::GraphicsPath path;
    RoundPath(path, f, static_cast<float>(radius) - w / 2);
    Gdiplus::Pen pen(Gp(color), w);
    canvas.gfx.DrawPath(&pen, &path);
}

void FillCircle(HDC dc, int x, int y, int diameter, COLORREF color) {
    Canvas canvas(dc);
    Gdiplus::SolidBrush brush(Gp(color));
    canvas.gfx.FillEllipse(&brush, x, y, diameter, diameter);
}

void DrawSwitch(HDC dc, const RECT& track, bool on, bool hot, bool enabled) {
    COLORREF fill = on ? (hot ? col::accentHot : col::accent) : (hot ? col::switchOffHot : col::switchOff);
    if (!enabled) {
        fill = on ? col::accentOff : col::switchOff;
    }
    FillRound(dc, track, Height(track) / 2, fill);
    const int inset = Px(2), d = Height(track) - 2 * inset;
    FillCircle(dc, on ? track.right - inset - d : track.left + inset, track.top + inset, d,
               on ? col::white : col::thumbOff);
}

// The switch at the right end of a plugin row; also its click target.
RECT SwitchRect(const RECT& row) {
    const int mid = (row.top + row.bottom) / 2;
    return { row.right - Px(46), mid - Px(9), row.right - Px(12), mid + Px(9) };
}

constexpr int kColumns[] = { 12, 300, 480 };  // DIP from the list's left edge: name, type, status
constexpr int kRowHeight = 27, kVisibleRows = 4;

struct Look {
    const wchar_t* glyph;
    std::wstring text;
    COLORREF fill, border, fg;
};

Look RuntimePill() {
    if (g.scan == Scan::Detect) {
        return { nullptr, L"Detecting runtime directory...", col::neutral, col::inputBorder, col::muted };
    }
    if (g.scan == Scan::Resolve) {
        return { nullptr, L"Scanning folder...", col::neutral, col::inputBorder, col::muted };
    }
    if (g.runtime.found) {
        std::wstring where = L"target directory";
        const fs::path relative = fs::path(g.runtime.resolvedDir).lexically_relative(g.typed);
        if (!relative.empty() && relative != L".") {
            where = relative.native().starts_with(L"..") ? g.runtime.resolvedDir : relative.wstring();
        }
        return { kCheckGlyph, g.runtime.detectedExeName + L" detected in " + where, col::okFill, col::okBorder,
                 col::ok };
    }
    const wchar_t* text = g.typed.empty()    ? L"No runtime found. Choose the game folder"
                          : g.target.empty() ? L"Folder not found"
                                             : L"No game executable found in this folder";
    return { kWarningGlyph, text, col::warnFill, col::warnBorder, col::warn };
}

Look ProxyLine() {
    if (g.target.empty()) {
        return { nullptr, L"Status: Choose the game folder first", 0, 0, col::muted };
    }
    const viceasi::ProxyStatus& status = g.status[g.proxy];
    const std::wstring name = kProxies[g.proxy];
    switch (status.state) {
    case viceasi::ProxyState::ViceASI:
        return { nullptr,
                 L"Status: ViceASI v" + ShortVersion(status.version) + L" installed" +
                     (status.hasOriginalBackup ? L", chain-loading " + OrigName(name) : L""),
                 0, 0, col::muted };
    case viceasi::ProxyState::ThirdParty:
        return { nullptr,
                 L"Status: Third-party " + name + L" found. " +
                     (Checked(kChain) ? L"It will be kept as " + OrigName(name) : L"Turn on chain-load to keep it"),
                 0, 0, col::warn };
    case viceasi::ProxyState::Missing:
        break;
    }
    return { nullptr, L"Status: Ready to install", 0, 0, col::muted };
}

RECT CardTitle(int card) {
    const RECT& c = geo.cards[card];
    return { c.left + Px(16), c.top + Px(11), c.right - Px(16), c.top + Px(31) };
}

void DrawPill(HDC dc, const Look& look, const RECT& card) {
    const int height = Px(22), right = card.right - Px(16), top = card.top + Px(10);
    const int glyphWidth = look.glyph ? Measure(dc, look.glyph, g.fGlyphSmall).cx + Px(7) : 0;
    const int width =
        std::min(Width(card) - Px(200), Px(26) + glyphWidth + static_cast<int>(Measure(dc, look.text, g.fBody).cx));
    const RECT pill{ right - width, top, right, top + height };
    Panel(dc, pill, height / 2, look.fill, look.border);
    RECT inner{ pill.left + Px(11), pill.top, pill.right - Px(11), pill.bottom };
    if (look.glyph) {
        Label(dc, look.glyph, inner, g.fGlyphSmall, look.fg);
        inner.left += glyphWidth;
    }
    Label(dc, look.text, inner, g.fBody, look.fg);
}

RECT BannerTextRect() {
    RECT r = geo.banner;
    InflateRect(&r, -Px(12), -Px(4));
    return r;
}

int BannerTextHeight(HDC dc, const std::wstring& text) {
    RECT r = BannerTextRect();
    SelectObject(dc, g.fBody);
    DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    return Height(r);
}

void PaintWindow(HDC target) {
    RECT client{};
    GetClientRect(g.wnd, &client);
    Buffer buffer(target, client);
    const HDC dc = buffer.dc();
    Fill(dc, client, col::bg);

    // Header
    const std::wstring title = L"ViceASI Setup & Plugin Manager";
    const RECT titleRect = Dip(20, 14, 400, 42);
    Label(dc, title, titleRect, g.fTitle, col::white);
    const int mid = (titleRect.top + titleRect.bottom) / 2;
    int x = titleRect.left + Measure(dc, title, g.fTitle).cx + Px(10);
    FillCircle(dc, x, mid - Px(3), Px(6), col::accent);
    x += Px(16);
    const std::wstring version = L"v" VICEASI_VERSION;
    const RECT badge{ x, mid - Px(9), x + Measure(dc, version, g.fCaption).cx + Px(16), mid + Px(9) };
    FillRound(dc, badge, Height(badge) / 2, col::badge);
    Label(dc, version, badge, g.fCaption, col::sky, DT_CENTER);
    Label(dc, L"Seamless proxy DLL loader and plugin manager for ASI mods.", Dip(20, 42, 410, 60), g.fBody,
          col::muted);

    if (!g.banner.empty()) {
        const COLORREF fill[] = { col::okFill, col::warnFill, col::errFill };
        const COLORREF border[] = { col::okBorder, col::warnBorder, col::errBorder };
        const COLORREF fg[] = { col::ok, col::warn, col::err };
        const auto tone = static_cast<size_t>(g.bannerTone);
        Panel(dc, geo.banner, Px(6), fill[tone], border[tone]);
        RECT text = BannerTextRect();
        const int offset = (Height(text) - BannerTextHeight(dc, g.banner)) / 2;
        text.top += offset;
        SetTextColor(dc, fg[tone]);
        DrawTextW(dc, g.banner.c_str(), -1, &text, DT_WORDBREAK | DT_NOPREFIX);
    }

    // Cards. Card 1's title is a real static control, so the path box has an accessible name.
    const wchar_t* const titles[] = { nullptr, L"Loader Settings", L"Installed Plugins" };
    for (int i = 0; i < 3; ++i) {
        Panel(dc, geo.cards[i], Px(8), col::card, col::cardBorder);
        if (titles[i]) {
            Label(dc, titles[i], CardTitle(i), g.fHeading, col::white);
        }
    }

    Panel(dc, geo.input, Px(6), col::input, g.pathFocused ? col::accent : col::inputBorder);
    DrawPill(dc, RuntimePill(), geo.cards[0]);

    const Look line = ProxyLine();
    RECT status = CardTitle(1);
    status.left += Px(140);
    Label(dc, line.text, status, g.fBody, line.fg, DT_RIGHT);
    Panel(dc, geo.segments, Height(geo.segments) / 2, col::input, col::cardBorder);

    Label(dc, L"plugins/", CardTitle(2), g.fBody, col::muted, DT_RIGHT);
    const wchar_t* const headers[] = { L"Plugin Name", L"Type", L"Status" };
    for (int i = 0; i < 3; ++i) {
        Label(dc, headers[i], { geo.list.left + Px(kColumns[i]), geo.list.top - Px(22), geo.list.right, geo.list.top },
              g.fCaption, col::muted);
    }
    Fill(dc, { geo.list.left, geo.list.top - Hairline(), geo.list.right, geo.list.top }, col::divider);
    if (g.plugins.empty()) {
        Label(dc,
              g.target.empty() ? L"Choose the game folder to manage its plugins."
                               : L"No plugins yet. Click + Add .asi... or drop .asi files onto this card.",
              geo.list, g.fBody, col::muted, DT_CENTER);
    } else {
        Label(dc, L"Drop .asi files here to add them", geo.hint, g.fCaption, col::muted, DT_RIGHT);
    }
}

const ButtonDef* FindButton(int id) {
    for (const ButtonDef& def : kButtons) {
        if (def.id == id) {
            return &def;
        }
    }
    return nullptr;
}

COLORREF Behind(int id) {
    if (id >= kSeg0 && id <= kSeg2) return col::input;
    if (id >= kOpenPlugins) return col::bg;
    return col::card;
}

void DrawButton(const ButtonDef& def, const NMCUSTOMDRAW& draw) {
    const HWND button = draw.hdr.hwndFrom;
    const bool hot = (draw.uItemState & CDIS_HOT) != 0;
    const bool down = (draw.uItemState & CDIS_SELECTED) != 0;
    const bool disabled = (draw.uItemState & CDIS_DISABLED) != 0;
    const bool focused = (draw.uItemState & CDIS_FOCUS) != 0 &&
                         (SendMessageW(button, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) == 0;
    const bool checked = Button_GetCheck(button) == BST_CHECKED;
    const std::wstring text = WindowText(button);

    Buffer buffer(draw.hdc, draw.rc);
    const HDC dc = buffer.dc();
    const RECT r = buffer.rect();
    Fill(dc, r, Behind(def.id));
    int radius = Px(6);

    switch (def.kind) {
    case Kind::Primary:
        FillRound(dc, r, radius, disabled ? col::accentOff : down ? col::accentDown : hot ? col::accentHot : col::accent);
        Label(dc, text, r, g.fBold, disabled ? col::muted : col::white, DT_CENTER);
        break;
    case Kind::Secondary:
    case Kind::Danger:
    case Kind::Icon: {
        Panel(dc, r, radius, disabled ? col::button : down ? col::buttonDown : hot ? col::buttonHot : col::button,
              col::inputBorder);
        const COLORREF fg = disabled ? col::faint : def.kind == Kind::Danger ? col::coral : col::body;
        if (def.kind == Kind::Icon) {
            Label(dc, kRefreshGlyph, r, g.fGlyph, fg, DT_CENTER);
        } else {
            Label(dc, text, r, g.fBody, fg, DT_CENTER);
        }
        break;
    }
    case Kind::Ghost: {
        if ((hot || down) && !disabled) {
            FillRound(dc, r, radius, col::buttonHot);
        }
        const COLORREF fg = disabled ? col::faint : col::sky;
        const int glyph = Measure(dc, kSearchGlyph, g.fGlyphSmall).cx, gap = Px(7);
        const int left = (Width(r) - glyph - gap - Measure(dc, text, g.fBody).cx) / 2;
        Label(dc, kSearchGlyph, { left, 0, left + glyph, r.bottom }, g.fGlyphSmall, fg);
        Label(dc, text, { left + glyph + gap, 0, r.right, r.bottom }, g.fBody, fg);
        break;
    }
    case Kind::Link:
        Label(dc, text + L" ↗", { Px(4), 0, r.right, r.bottom }, g.fBody,
              disabled ? col::faint : hot ? col::white : col::muted);
        break;
    case Kind::Segment:
        radius = Height(r) / 2;
        if (checked) {
            FillRound(dc, r, radius, col::accent);
        }
        Label(dc, text, r, checked ? g.fBold : g.fBody, checked ? col::white : hot ? col::body : col::muted, DT_CENTER);
        break;
    case Kind::Toggle: {
        const int mid = Height(r) / 2;
        const RECT track{ 0, mid - Px(9), Px(34), mid + Px(9) };
        DrawSwitch(dc, track, checked, hot, !disabled);
        Label(dc, text, { track.right + Px(10), 0, r.right, r.bottom }, g.fBody, disabled ? col::faint : col::body);
        break;
    }
    }
    if (focused) {
        Outline(dc, r, radius, col::accent);
    }
}

void DrawPluginRow(const DRAWITEMSTRUCT& item) {
    if (item.itemID >= g.plugins.size()) {
        return;
    }
    const viceasi::PluginInfo& plugin = g.plugins[item.itemID];
    Buffer buffer(item.hDC, item.rcItem);
    const HDC dc = buffer.dc();
    const RECT r = buffer.rect();
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    Fill(dc, r, selected ? col::selected : col::card);

    const std::wstring name = DisplayName(plugin);
    Label(dc, name, { Px(kColumns[0]), 0, Px(kColumns[1] - 10), r.bottom }, g.fBody,
          plugin.enabled || selected ? col::white : col::muted);
    Label(dc, PluginType(name), { Px(kColumns[1]), 0, Px(kColumns[2] - 10), r.bottom }, g.fBody, col::muted);

    const std::wstring state = plugin.enabled ? L"Active" : L"Disabled";
    const int mid = Height(r) / 2, left = Px(kColumns[2]);
    const RECT badge{ left, mid - Px(10), left + Measure(dc, state, g.fCaption).cx + Px(18), mid + Px(10) };
    Panel(dc, badge, Height(badge) / 2, plugin.enabled ? col::okFill : col::neutral,
          plugin.enabled ? col::okBorder : col::inputBorder);
    Label(dc, state, badge, g.fCaption, plugin.enabled ? col::ok : col::muted, DT_CENTER);

    DrawSwitch(dc, SwitchRect(r), plugin.enabled, false, true);
    Fill(dc, { 0, r.bottom - Hairline(), r.right, r.bottom }, col::divider);
    if ((item.itemState & ODS_FOCUS) != 0 && GetFocus() == g.list &&
        (SendMessageW(g.list, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) == 0) {
        Outline(dc, r, Px(4), col::accent);
    }
}

// ------------------------------------------------------------------ layout

void Move(int id, const RECT& r) {
    SetWindowPos(Item(id), nullptr, r.left, r.top, Width(r), Height(r), SWP_NOZORDER | SWP_NOACTIVATE);
}

// Fixed 740 x 560 DIP client area; everything scales with the monitor's DPI.
void Layout() {
    geo.cards[0] = Dip(20, 70, 720, 152);
    geo.cards[1] = Dip(20, 164, 720, 276);
    geo.cards[2] = Dip(20, 288, 720, 502);
    geo.banner = Dip(420, 14, 720, 60);
    geo.input = Dip(36, 108, 488, 138);
    geo.segments = Dip(36, 202, 704, 232);
    geo.list = Dip(36, 346, 704, 0);
    geo.list.bottom = geo.list.top + kVisibleRows * Px(kRowHeight);  // whole rows at every scale
    geo.hint = Dip(340, 462, 704, 490);

    RECT title = CardTitle(0);
    title.right = title.left + Px(200);
    Move(kTitleLabel, title);

    // The edit box sits inside the painted frame, centred on one line of text.
    const HDC dc = GetDC(g.wnd);
    SelectObject(dc, g.fBody);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    ReleaseDC(g.wnd, dc);
    const int height = metrics.tmHeight + Px(2);
    const int top = (geo.input.top + geo.input.bottom - height) / 2;
    Move(kPath, { geo.input.left + Px(10), top, geo.input.right - Px(10), top + height });
    Move(kBrowse, Dip(496, 108, 584, 138));
    Move(kDetect, Dip(592, 108, 704, 138));

    RECT inner = geo.segments;
    InflateRect(&inner, -Px(3), -Px(3));
    for (int i = 0; i < 3; ++i) {
        Move(kSeg0 + i, { inner.left + Width(inner) * i / 3, inner.top, inner.left + Width(inner) * (i + 1) / 3,
                          inner.bottom });
    }
    Move(kChain, Dip(36, 242, 330, 264));
    Move(kLog, Dip(350, 242, 560, 264));

    Move(kList, geo.list);
    Move(kAdd, Dip(36, 462, 148, 490));
    Move(kRemove, Dip(156, 462, 284, 490));
    Move(kRefresh, Dip(292, 462, 322, 490));

    Move(kOpenPlugins, Dip(16, 514, 176, 544));
    Move(kViewLog, Dip(184, 514, 324, 544));
    Move(kUninstall, Dip(472, 514, 572, 544));
    Move(kInstall, Dip(580, 514, 720, 544));
}

HFONT MakeFont(int tenthsOfPoint, int weight, const wchar_t* face) {
    LOGFONTW font{};
    font.lfHeight = -MulDiv(tenthsOfPoint, static_cast<int>(g.dpi), 720);
    font.lfWeight = weight;
    font.lfCharSet = DEFAULT_CHARSET;
    font.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(font.lfFaceName, face);
    return CreateFontIndirectW(&font);
}

void CreateFonts() {
    HFONT* const slots[] = { &g.fTitle, &g.fBody, &g.fBold, &g.fHeading, &g.fCaption, &g.fGlyph, &g.fGlyphSmall };
    HFONT old[std::size(slots)]{};
    for (size_t i = 0; i < std::size(slots); ++i) {
        old[i] = *slots[i];
    }
    g.fTitle = MakeFont(140, FW_BOLD, L"Segoe UI");
    g.fBody = MakeFont(90, FW_NORMAL, L"Segoe UI");
    g.fBold = MakeFont(90, FW_BOLD, L"Segoe UI");
    g.fHeading = MakeFont(100, FW_SEMIBOLD, L"Segoe UI");
    g.fCaption = MakeFont(80, FW_NORMAL, L"Segoe UI");
    g.fGlyph = MakeFont(100, FW_NORMAL, kGlyphFont);
    g.fGlyphSmall = MakeFont(80, FW_NORMAL, kGlyphFont);
    SendMessageW(g.path, WM_SETFONT, reinterpret_cast<WPARAM>(g.fBody), TRUE);
    SendMessageW(Item(kTitleLabel), WM_SETFONT, reinterpret_cast<WPARAM>(g.fHeading), TRUE);
    for (HFONT font : old) {
        if (font) {
            DeleteObject(font);
        }
    }
}

// Row height is fixed when a list view is created, so a DPI change rebuilds it.
void CreateList() {
    if (g.list) {
        DestroyWindow(g.list);
    }
    g.list = CreateWindowExW(0, WC_LISTVIEWW, L"Installed plugins",
                             WS_CHILD | WS_TABSTOP | WS_GROUP | LVS_REPORT | LVS_OWNERDRAWFIXED | LVS_NOCOLUMNHEADER |
                                 LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                             0, 0, 0, 0, g.wnd, IdMenu(kList), GetModuleHandleW(nullptr), nullptr);
    ListView_SetExtendedListViewStyle(g.list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    SetWindowTheme(g.list, L"DarkMode_Explorer", nullptr);  // dark scroll bar
    ListView_SetBkColor(g.list, col::card);
    const wchar_t* const names[] = { L"Plugin Name", L"Type", L"Status" };
    for (int i = 0; i < 3; ++i) {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH;
        column.pszText = const_cast<LPWSTR>(names[i]);
        column.cx = Px(100);
        ListView_InsertColumn(g.list, i, &column);
    }
    SetWindowPos(g.list, Item(kLog), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);  // tab order
}

void PlaceWindow(const RECT* suggested) {
    const auto style = static_cast<DWORD>(GetWindowLongPtrW(g.wnd, GWL_STYLE));
    RECT frame{ 0, 0, Px(740), Px(560) };
    AdjustWindowRectExForDpi(&frame, style, FALSE, 0, GetDpiForWindow(g.wnd));
    int x = 0, y = 0;
    if (suggested) {
        x = suggested->left;
        y = suggested->top;
    } else {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);  // primary monitor
        x = work.left + (Width(work) - Width(frame)) / 2;
        y = work.top + (Height(work) - Height(frame)) / 2;
    }
    SetWindowPos(g.wnd, nullptr, x, y, Width(frame), Height(frame), SWP_NOZORDER | SWP_NOACTIVATE);
}

// ------------------------------------------------------------------ state updates

int SelectedPlugin() { return g.list ? ListView_GetNextItem(g.list, -1, LVNI_SELECTED) : -1; }

std::wstring SelectedName() {
    const int i = SelectedPlugin();
    return i >= 0 && static_cast<size_t>(i) < g.plugins.size() ? DisplayName(g.plugins[i]) : L"";
}

void Enable(int id, bool on) {
    const HWND control = Item(id);
    if (!on && GetFocus() == control) {
        SetFocus(g.path);  // a disabled control would strand keyboard focus
    }
    EnableWindow(control, on);
}

void UpdateControls() {
    const bool ready = !g.target.empty() && g.scan == Scan::None;
    const viceasi::ProxyStatus& status = g.status[g.proxy];
    Enable(kInstall, ready);
    Enable(kUninstall, ready && (status.state == viceasi::ProxyState::ViceASI || status.hasOriginalBackup));
    Enable(kAdd, ready);
    Enable(kRefresh, ready);
    Enable(kOpenPlugins, ready);
    Enable(kViewLog, ready);
    Enable(kRemove, ready && SelectedPlugin() >= 0);
    InvalidateRect(g.wnd, nullptr, FALSE);
}

void PopulateList(const std::wstring& keepSelected) {
    SendMessageW(g.list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g.list);
    int select = -1;
    for (int i = 0; i < static_cast<int>(g.plugins.size()); ++i) {
        std::wstring name = DisplayName(g.plugins[i]);
        std::wstring type = PluginType(name);
        std::wstring state = g.plugins[i].enabled ? L"Active" : L"Disabled";
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = i;
        item.pszText = name.data();
        ListView_InsertItem(g.list, &item);
        ListView_SetItemText(g.list, i, 1, type.data());
        ListView_SetItemText(g.list, i, 2, state.data());
        if (SameText(name, keepSelected)) {
            select = i;
        }
    }
    if (select >= 0) {
        ListView_SetItemState(g.list, select, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(g.list, select, FALSE);
    }
    SendMessageW(g.list, WM_SETREDRAW, TRUE, 0);
    // No taller than its rows: below them the card shows through instead of the list's empty area.
    const int rows = std::min(static_cast<int>(g.plugins.size()), kVisibleRows);
    SetWindowPos(g.list, nullptr, 0, 0, Width(geo.list), rows * Px(kRowHeight), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(g.list, rows ? SW_SHOW : SW_HIDE);
    // Rows span exactly the client width, measured now that the vertical scroll bar is settled,
    // so no horizontal scroll bar appears.
    RECT client{};
    GetClientRect(g.list, &client);
    ListView_SetColumnWidth(g.list, 0, Px(kColumns[1]));
    ListView_SetColumnWidth(g.list, 1, Px(kColumns[2] - kColumns[1]));
    ListView_SetColumnWidth(g.list, 2, std::max(Px(40), Width(client) - Px(kColumns[2])));
    InvalidateRect(g.list, nullptr, TRUE);
}

void RefreshPlugins(const std::wstring& keepSelected) {
    g.plugins = g.target.empty() ? std::vector<viceasi::PluginInfo>{} : viceasi::ListPlugins(g.target);
    PopulateList(keepSelected);
    UpdateControls();
}

void RefreshState(bool targetChanged) {
    const std::wstring keep = targetChanged ? L"" : SelectedName();
    for (int i = 0; i < 3; ++i) {
        g.status[i] = g.target.empty() ? viceasi::ProxyStatus{} : viceasi::InspectProxyStatus(g.target, kProxies[i]);
    }
    if (targetChanged) {
        for (int i = 0; i < 3; ++i) {
            if (g.status[i].state == viceasi::ProxyState::ViceASI) {
                g.proxy = i;  // manage the DLL that's already installed
                break;
            }
        }
        CheckRadioButton(g.wnd, kSeg0, kSeg2, kSeg0 + g.proxy);
        const fs::path ini = fs::path(g.target) / L"ViceASI.ini";
        SetChecked(kLog, g.target.empty() || GetPrivateProfileIntW(L"General", L"EnableLog", 1, ini.c_str()) != 0);
    }
    if (g.status[g.proxy].state == viceasi::ProxyState::ThirdParty) {
        SetChecked(kChain, true);
    }
    RefreshPlugins(keep);
}

void ShowBanner(const std::wstring& text, Tone tone) {
    const HDC dc = GetDC(g.wnd);
    const int needed = BannerTextHeight(dc, text);
    ReleaseDC(g.wnd, dc);
    if (needed > Height(BannerTextRect())) {  // too long for the strip
        MessageBoxW(g.wnd, text.c_str(), L"ViceASI Setup",
                    MB_OK | (tone == Tone::Error ? MB_ICONERROR : tone == Tone::Warn ? MB_ICONWARNING : MB_ICONINFORMATION));
        return;
    }
    g.banner = text;
    g.bannerTone = tone;
    SetTimer(g.wnd, kBannerTimer, tone == Tone::Ok ? 5000 : 10000, nullptr);
    InvalidateRect(g.wnd, &geo.banner, FALSE);
}

void SetPathText(const std::wstring& text) {
    g.typed = text;  // first: OnPathTyped ignores the EN_CHANGE this causes
    SetWindowTextW(g.path, text.c_str());
    Edit_SetSel(g.path, text.size(), text.size());
}

// Scans run on a worker thread; the result comes back as WM_SCAN_DONE.
void StartScan(Scan kind, const std::wstring& path, bool manual, bool showResolved) {
    KillTimer(g.wnd, kTypingTimer);
    g.scan = kind;
    auto job = std::make_unique<ScanJob>();
    job->generation = ++g.generation;
    job->manual = manual;
    job->showResolved = showResolved;
    // shortcut: the thread is detached and may still be scanning at exit; it touches no globals.
    std::thread([wnd = g.wnd, kind, path, job = std::move(job)]() mutable {
        try {
            job->info = kind == Scan::Detect ? viceasi::AutoDetectRuntimeDirectory()
                                             : viceasi::ResolveRuntimeDirectory(path);
        } catch (const std::exception&) {
            job->info = {};
        }
        if (PostMessageW(wnd, WM_SCAN_DONE, 0, reinterpret_cast<LPARAM>(job.get()))) {
            static_cast<void>(job.release());  // the window owns it now
        }
    }).detach();
    UpdateControls();
}

void OnScanDone(std::unique_ptr<ScanJob> job) {
    if (job->generation != g.generation) {
        return;  // the path changed while this was scanning
    }
    const bool detecting = g.scan == Scan::Detect;
    g.scan = Scan::None;
    if (detecting && !job->info.found) {
        if (job->manual) {
            ShowBanner(L"Couldn't find the game automatically. Use Browse... to pick its folder.", Tone::Warn);
        }
        UpdateControls();  // keep the folder that was there
        return;
    }
    g.runtime = job->info;
    if (job->info.found && (detecting || job->showResolved)) {
        SetPathText(job->info.resolvedDir);
    }
    g.target = job->info.found ? job->info.resolvedDir : IsFolder(g.typed) ? g.typed : L"";
    RefreshState(true);
}

void OnPathTyped() {
    const std::wstring text = WindowText(g.path);
    if (text == g.typed) {
        return;  // our own SetPathText, not the user
    }
    g.typed = text;
    ++g.generation;  // drop any scan still running for the old path
    g.scan = Scan::Resolve;
    g.runtime = {};
    g.target.clear();
    RefreshState(true);
    SetTimer(g.wnd, kTypingTimer, 300, nullptr);
}

// ------------------------------------------------------------------ actions

std::wstring FileSystemPath(IShellItem* item) {
    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        return {};
    }
    std::wstring result = path;
    CoTaskMemFree(path);
    return result;
}

ComPtr<IFileOpenDialog> OpenDialog(FILEOPENDIALOGOPTIONS extra, const wchar_t* title) {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return nullptr;
    }
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | extra | FOS_FORCEFILESYSTEM);
    dialog->SetTitle(title);
    return dialog;
}

void Browse() {
    const ComPtr<IFileOpenDialog> dialog = OpenDialog(FOS_PICKFOLDERS | FOS_PATHMUSTEXIST, L"Choose the game folder");
    if (!dialog) {
        return;
    }
    ComPtr<IShellItem> start;
    if (IsFolder(g.typed) &&
        SUCCEEDED(SHCreateItemFromParsingName(g.typed.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        dialog->SetFolder(start.Get());
    }
    ComPtr<IShellItem> picked;
    if (FAILED(dialog->Show(g.wnd)) || FAILED(dialog->GetResult(&picked))) {
        return;
    }
    const std::wstring folder = FileSystemPath(picked.Get());
    if (folder.empty()) {
        return;
    }
    SetPathText(folder);
    g.runtime = {};
    g.target.clear();
    StartScan(Scan::Resolve, folder, false, true);
    RefreshState(true);
}

std::vector<std::wstring> PickPlugins() {
    std::vector<std::wstring> paths;
    const ComPtr<IFileOpenDialog> dialog = OpenDialog(FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST, L"Add ASI plugins");
    if (!dialog) {
        return paths;
    }
    const COMDLG_FILTERSPEC types[] = { { L"ASI plugins (*.asi)", L"*.asi" } };
    dialog->SetFileTypes(1, types);
    ComPtr<IShellItemArray> items;
    DWORD count = 0;
    if (FAILED(dialog->Show(g.wnd)) || FAILED(dialog->GetResults(&items)) || FAILED(items->GetCount(&count))) {
        return paths;
    }
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(items->GetItemAt(i, &item))) {
            if (std::wstring path = FileSystemPath(item.Get()); !path.empty()) {
                paths.push_back(path);
            }
        }
    }
    return paths;
}

void AddFiles(const std::vector<std::wstring>& files, size_t skipped) {
    if (g.target.empty()) {
        ShowBanner(L"Choose the game folder first.", Tone::Warn);
        return;
    }
    if (files.empty()) {
        if (skipped) {
            ShowBanner(L"Only .asi files can be added.", Tone::Warn);
        }
        return;
    }
    const viceasi::Result result = viceasi::AddPlugins(g.target, files);
    RefreshPlugins(files.size() == 1 ? fs::path(files[0]).filename().wstring() : SelectedName());
    if (!result.ok) {
        ShowBanner(result.error, Tone::Error);
        return;
    }
    std::wstring text = L"Added " + std::to_wstring(files.size()) + (files.size() == 1 ? L" plugin" : L" plugins");
    if (skipped) {
        text += L", skipped " + std::to_wstring(skipped) + L" non-.asi " + (skipped == 1 ? L"file" : L"files");
    }
    ShowBanner(text + L".", Tone::Ok);
}

void OnDrop(HDROP drop) {
    std::vector<std::wstring> files;
    size_t skipped = 0;
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        std::wstring file(DragQueryFileW(drop, i, nullptr, 0), L'\0');
        DragQueryFileW(drop, i, file.data(), static_cast<UINT>(file.size() + 1));
        if (Lower(file).ends_with(L".asi")) {
            files.push_back(file);
        } else {
            ++skipped;
        }
    }
    DragFinish(drop);
    AddFiles(files, skipped);
}

void TogglePlugin(int index) {
    if (index < 0 || static_cast<size_t>(index) >= g.plugins.size()) {
        return;
    }
    viceasi::PluginInfo& plugin = g.plugins[index];
    const viceasi::Result result = viceasi::SetPluginEnabled(g.target, plugin.fileName, !plugin.enabled);
    if (!result.ok) {
        ShowBanner(result.error, Tone::Error);
        return;
    }
    // Updated in place: rebuilding the list inside its own click notification is asking for trouble.
    const std::wstring name = DisplayName(plugin);
    plugin.enabled = !plugin.enabled;
    plugin.fileName = plugin.enabled ? name : name + L".disabled";
    std::wstring state = plugin.enabled ? L"Active" : L"Disabled";
    ListView_SetItemText(g.list, index, 2, state.data());
    ListView_RedrawItems(g.list, index, index);
}

void RemoveSelected() {
    const int index = SelectedPlugin();
    if (index < 0 || static_cast<size_t>(index) >= g.plugins.size()) {
        return;
    }
    const viceasi::PluginInfo plugin = g.plugins[index];
    const std::wstring question = L"Delete " + DisplayName(plugin) + L" from the plugins folder?\n\nThe file is deleted, "
                                  L"not moved to the Recycle Bin.";
    if (MessageBoxW(g.wnd, question.c_str(), L"Remove plugin", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
        return;
    }
    const viceasi::Result result = viceasi::RemovePlugin(g.target, plugin.fileName);
    RefreshPlugins(L"");
    if (result.ok) {
        ShowBanner(L"Removed " + DisplayName(plugin) + L".", Tone::Ok);
    } else {
        ShowBanner(result.error, Tone::Error);
    }
}

void Install() {
    viceasi::InstallOptions options;
    options.targetDir = g.target;
    options.proxyName = kProxies[g.proxy];
    options.chainThirdParty = Checked(kChain);
    options.enableLog = Checked(kLog);
    const bool chaining = g.status[g.proxy].state == viceasi::ProxyState::ThirdParty;
    const viceasi::Result result = viceasi::InstallViceASI(options);
    RefreshState(false);
    if (!result.ok) {
        MessageBoxW(g.wnd, result.error.c_str(), L"ViceASI Setup", MB_OK | MB_ICONERROR);
        return;
    }
    ShowBanner(L"Installed as " + options.proxyName +
                   (chaining ? L". The other mod's DLL now loads as " + OrigName(options.proxyName) : L"") + L".",
               Tone::Ok);
}

void Uninstall() {
    const std::wstring name = kProxies[g.proxy];
    const bool restoring = g.status[g.proxy].hasOriginalBackup;
    const viceasi::Result result = viceasi::UninstallViceASI(g.target, name);
    RefreshState(false);
    if (!result.ok) {
        MessageBoxW(g.wnd, result.error.c_str(), L"ViceASI Setup", MB_OK | MB_ICONERROR);
        return;
    }
    ShowBanner(restoring ? L"ViceASI removed and the original " + name + L" restored. Plugins were kept."
                         : L"ViceASI removed. Your plugins were kept.",
               Tone::Ok);
}

void OpenInShell(const fs::path& path) {
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(g.wnd, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        ShowBanner(L"Windows couldn't open " + path.filename().wstring() + L".", Tone::Error);
    }
}

void OnCommand(int id, int code) {
    if (id == kPath) {
        if (code == EN_CHANGE) {
            OnPathTyped();
        } else if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
            g.pathFocused = code == EN_SETFOCUS;
            InvalidateRect(g.wnd, &geo.input, FALSE);
        }
        return;
    }
    if (code != BN_CLICKED) {
        return;
    }
    switch (id) {
    case kBrowse: Browse(); break;
    case kDetect: StartScan(Scan::Detect, L"", true, false); break;
    case kSeg0:
    case kSeg1:
    case kSeg2:
        g.proxy = id - kSeg0;
        if (g.status[g.proxy].state == viceasi::ProxyState::ThirdParty) {
            SetChecked(kChain, true);
        }
        UpdateControls();
        break;
    case kChain: UpdateControls(); break;  // the status line mentions chain-loading
    case kAdd: AddFiles(PickPlugins(), 0); break;
    case kRemove: RemoveSelected(); break;
    case kRefresh: RefreshState(false); break;
    case kOpenPlugins: {
        const fs::path folder = fs::path(g.target) / L"plugins";
        std::error_code ec;
        fs::create_directories(folder, ec);
        OpenInShell(folder);
        break;
    }
    case kViewLog: {
        const fs::path log = vicesuite::DataDir(L"ViceASI") / L"ViceASI.log";
        std::error_code ec;
        if (fs::exists(log, ec)) {
            OpenInShell(log);
        } else {
            ShowBanner(L"No ViceASI.log yet. The game writes it at startup while logging is on.", Tone::Warn);
        }
        break;
    }
    case kUninstall: Uninstall(); break;
    case kInstall: Install(); break;
    default: break;
    }
}

LRESULT OnNotify(const NMHDR& header) {
    const int id = static_cast<int>(header.idFrom);
    if (id == kList) {
        if (header.code == NM_CLICK) {
            const auto& click = reinterpret_cast<const NMITEMACTIVATE&>(header);
            RECT row{};
            if (click.iItem >= 0 && ListView_GetItemRect(g.list, click.iItem, &row, LVIR_BOUNDS)) {
                const RECT toggle = SwitchRect(row);
                if (PtInRect(&toggle, click.ptAction)) {
                    TogglePlugin(click.iItem);
                }
            }
        } else if (header.code == LVN_KEYDOWN) {
            const WORD key = reinterpret_cast<const NMLVKEYDOWN&>(header).wVKey;
            if (key == VK_SPACE) {
                TogglePlugin(SelectedPlugin());
            } else if (key == VK_DELETE) {
                RemoveSelected();
            }
        } else if (header.code == LVN_ITEMCHANGED) {
            Enable(kRemove, !g.target.empty() && g.scan == Scan::None && SelectedPlugin() >= 0);
        }
        return 0;
    }
    if (header.code == NM_CUSTOMDRAW) {
        if (const ButtonDef* def = FindButton(id)) {
            const auto& draw = reinterpret_cast<const NMCUSTOMDRAW&>(header);
            if (draw.dwDrawStage == CDDS_PREPAINT) {
                DrawButton(*def, draw);
                return CDRF_SKIPDEFAULT;
            }
        }
    }
    return CDRF_DODEFAULT;
}

void OnCreate(HWND wnd) {
    g.wnd = wnd;
    g.dpi = Dpi(GetDpiForWindow(wnd));
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(wnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    g.inputBrush = CreateSolidBrush(col::input);
    g.cardBrush = CreateSolidBrush(col::card);

    const HINSTANCE instance = GetModuleHandleW(nullptr);
    CreateWindowExW(0, L"STATIC", L"Target Directory", WS_CHILD | WS_VISIBLE | SS_NOPREFIX | SS_CENTERIMAGE, 0, 0, 0,
                    0, wnd, IdMenu(kTitleLabel), instance, nullptr);
    g.path = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | ES_AUTOHSCROLL, 0, 0, 0,
                             0, wnd, IdMenu(kPath), instance, nullptr);
    SendMessageW(g.path, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"The game folder, where its .exe is"));
    for (const ButtonDef& def : kButtons) {
        CreateWindowExW(0, L"BUTTON", def.text, WS_CHILD | WS_VISIBLE | def.style, 0, 0, 0, 0, wnd, IdMenu(def.id),
                        instance, nullptr);
    }
    CreateFonts();
    CreateList();
    CheckRadioButton(wnd, kSeg0, kSeg2, kSeg0);
    SetChecked(kLog, true);
    Layout();
    PlaceWindow(nullptr);
    DragAcceptFiles(wnd, TRUE);
    RefreshState(true);
    StartScan(Scan::Detect, L"", false, false);
}

void OnDpiChanged(UINT dpi, const RECT& suggested) {
    const std::wstring keep = SelectedName();
    g.dpi = Dpi(dpi);
    CreateFonts();
    CreateList();
    Layout();
    PlaceWindow(&suggested);
    PopulateList(keep);
    RedrawWindow(g.wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

LRESULT CALLBACK WndProc(HWND wnd, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_CREATE:
        OnCreate(wnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(wnd, &paint);
        PaintWindow(dc);
        EndPaint(wnd, &paint);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        const HDC dc = reinterpret_cast<HDC>(wp);
        const bool path = reinterpret_cast<HWND>(lp) == g.path;
        SetTextColor(dc, path ? col::body : col::white);
        SetBkColor(dc, path ? col::input : col::card);
        return reinterpret_cast<LRESULT>(path ? g.inputBrush : g.cardBrush);
    }
    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_NOTIFY:
        return OnNotify(*reinterpret_cast<const NMHDR*>(lp));
    case WM_MEASUREITEM: {
        auto& measure = *reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
        if (measure.CtlType == ODT_LISTVIEW) {
            measure.itemHeight = static_cast<UINT>(Px(kRowHeight));
            return TRUE;
        }
        break;
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
        if (item.CtlType == ODT_LISTVIEW) {
            DrawPluginRow(item);
            return TRUE;
        }
        break;
    }
    case WM_TIMER:
        KillTimer(wnd, wp);
        if (wp == kTypingTimer) {
            StartScan(Scan::Resolve, g.typed, false, false);
        } else if (wp == kBannerTimer) {
            g.banner.clear();
            InvalidateRect(wnd, &geo.banner, FALSE);
        }
        return 0;
    case WM_SCAN_DONE:
        OnScanDone(std::unique_ptr<ScanJob>(reinterpret_cast<ScanJob*>(lp)));
        return 0;
    case WM_DROPFILES:
        OnDrop(reinterpret_cast<HDROP>(wp));
        return 0;
    case WM_DPICHANGED:
        OnDpiChanged(HIWORD(wp), *reinterpret_cast<const RECT*>(lp));
        return 0;
    case WM_ACTIVATE:  // keep keyboard focus on the same control across Alt+Tab
        if (LOWORD(wp) == WA_INACTIVE) {
            g.lastFocus = GetFocus();
        } else {
            SetFocus(g.lastFocus && IsWindowEnabled(g.lastFocus) ? g.lastFocus : g.path);
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(wnd, message, wp, lp);
}

} // namespace

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int show) {
    (void)pev::AnchorIdentity();
    // DLLs loaded by name come from System32 only, never from the folder setup was started in.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
        return 1;
    }
    const Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplus = 0;
    Gdiplus::GdiplusStartup(&gdiplus, &gdiplusInput, nullptr);
    const INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&controls);

    WNDCLASSEXW windowClass{ sizeof(windowClass) };
    windowClass.lpfnWndProc = WndProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));  // assets/app.ico
    windowClass.lpszClassName = L"ViceASISetup";
    RegisterClassExW(&windowClass);
    const HWND wnd = CreateWindowExW(0, windowClass.lpszClassName, L"ViceASI Setup",
                                     WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                                     CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr,
                                     instance, nullptr);
    if (!wnd) {
        return 1;
    }
    SendMessageW(wnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(windowClass.hIcon));
    SendMessageW(wnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(windowClass.hIcon));
    ShowWindow(wnd, show);
    UpdateWindow(wnd);
    SetFocus(g.path);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(wnd, &message)) {  // Tab, arrow keys and Space between controls
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    Gdiplus::GdiplusShutdown(gdiplus);
    CoUninitialize();
    return static_cast<int>(message.wParam);
}
