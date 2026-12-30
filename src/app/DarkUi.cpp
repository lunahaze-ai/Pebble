#include "DarkUi.h"

#include <d2d1.h>
#include <dwmapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>

#include "../ui/Theme.h"

using Microsoft::WRL::ComPtr;

namespace pebble::darkui {
namespace {

constexpr int kInsetX = 9, kInsetY = 6;  // DIPs between a field's frame and its EDIT

int Px(float dip, UINT dpi) { return static_cast<int>(std::lround(dip * dpi / 96.f)); }

D2D1_COLOR_F Col(uint32_t c, float a = 1.f) {
  return D2D1::ColorF(((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, a);
}

COLORREF Rgb(uint32_t c) { return RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

constexpr wchar_t kHot[] = L"PebbleHot";
bool Hot(HWND h) { return GetPropW(h, kHot) != nullptr; }
bool Focused(const DRAWITEMSTRUCT* d) { return (d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT); }

LRESULT CALLBACK HoverProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
  if (msg == WM_MOUSEMOVE && !Hot(h)) {
    TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0};
    TrackMouseEvent(&t);
    SetPropW(h, kHot, reinterpret_cast<HANDLE>(1));
    InvalidateRect(h, nullptr, FALSE);
  } else if (msg == WM_MOUSELEAVE) {
    RemovePropW(h, kHot);
    InvalidateRect(h, nullptr, FALSE);
  } else if (msg == WM_NCDESTROY) {
    RemovePropW(h, kHot);
    RemoveWindowSubclass(h, HoverProc, id);
  }
  return DefSubclassProc(h, msg, wp, lp);
}

LRESULT CALLBACK HintProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR text) {
  if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, HintProc, id);
  const bool was = msg == WM_CHAR || msg == WM_KEYDOWN || msg == WM_PASTE || msg == WM_CUT || msg == WM_SETTEXT;
  const bool empty = was && !GetWindowTextLengthW(h);
  const LRESULT r = DefSubclassProc(h, msg, wp, lp);
  if (was && empty != !GetWindowTextLengthW(h)) InvalidateRect(h, nullptr, TRUE);  // the hint comes or goes
  if (msg == WM_PAINT && !GetWindowTextLengthW(h) && IsWindowEnabled(h)) {
    HDC dc = GetDC(h);
    RECT rc{};
    GetClientRect(h, &rc);
    HGDIOBJ of = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(h, WM_GETFONT, 0, 0)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, Rgb(theme::TextTertiary));
    if (GetFocus() == h) HideCaret(h);
    DrawTextW(dc, reinterpret_cast<const wchar_t*>(text), -1, &rc, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (GetFocus() == h) ShowCaret(h);
    SelectObject(dc, of);
    ReleaseDC(h, dc);
  }
  return r;
}

// One owner-drawn control: shapes through Direct2D, then its words through GDI, like the rest.
struct Canvas {
  ID2D1DCRenderTarget* rt;
  ComPtr<ID2D1SolidColorBrush> b;
  float w, h;
  Canvas(HDC dc, const RECT& rc, uint32_t bg)
      : rt(Target(dc, rc)), w(static_cast<float>(rc.right - rc.left)), h(static_cast<float>(rc.bottom - rc.top)) {
    if (!rt) return;
    rt->BeginDraw();
    rt->Clear(Col(bg));
    rt->CreateSolidColorBrush(Col(bg), &b);
  }
  ~Canvas() { if (rt) rt->EndDraw(); }
  explicit operator bool() const { return rt && b; }
  void Fill(float in, float r, uint32_t c, float a = 1) {
    b->SetColor(Col(c, a));
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(in, in, w - in, h - in), r, r), b.Get());
  }
  void Edge(float in, float r, uint32_t c, float a = 1, float t = 1) {
    b->SetColor(Col(c, a));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(in, in, w - in, h - in), r, r), b.Get(), t);
  }
  void Line(float x0, float y0, float x1, float y1, uint32_t c, float t) {
    b->SetColor(Col(c));
    rt->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), b.Get(), t);
  }
  void Dot(float x, float y, float r, uint32_t c) {
    b->SetColor(Col(c));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), b.Get());
  }
};

void Words(const DRAWITEMSTRUCT* d, RECT r, HFONT font, uint32_t col, UINT align) {
  wchar_t text[128] = L"";
  GetWindowTextW(d->hwndItem, text, 128);
  SetBkMode(d->hDC, TRANSPARENT);
  SetTextColor(d->hDC, Rgb(col));
  HGDIOBJ of = SelectObject(d->hDC, font);
  DrawTextW(d->hDC, text, -1, &r, align | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  SelectObject(d->hDC, of);
}

}  // namespace

ID2D1DCRenderTarget* Target(HDC dc, const RECT& rc) {
  static ComPtr<ID2D1Factory> factory;
  static ComPtr<ID2D1DCRenderTarget> rt;
  if (!factory && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()))) return nullptr;
  if (!rt) {
    const auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.f, 96.f);
    if (FAILED(factory->CreateDCRenderTarget(&props, &rt))) return nullptr;
  }
  if (FAILED(rt->BindDC(dc, &rc))) return nullptr;
  return rt.Get();
}

void StyleFrame(HWND h) {
  const BOOL dark = TRUE;
  DwmSetWindowAttribute(h, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
  const int round = 2;
  DwmSetWindowAttribute(h, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof(round));
  const COLORREF edge = Rgb(theme::base::CardEdge);
  DwmSetWindowAttribute(h, 34 /*DWMWA_BORDER_COLOR*/, &edge, sizeof(edge));
  SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

bool HandleFrame(HWND h, UINT msg, WPARAM wp, LPARAM lp, int header, LRESULT& out) {
  switch (msg) {
    case WM_NCCALCSIZE:  // no title bar or border of Windows' own: the page is the whole window
      out = 0;
      return true;
    case WM_NCACTIVATE:
      out = DefWindowProcW(h, msg, wp, -1);
      return true;
    case WM_NCHITTEST: {
      RECT r{};
      GetWindowRect(h, &r);
      out = static_cast<short>(HIWORD(lp)) < r.top + header ? HTCAPTION : HTCLIENT;
      return true;
    }
  }
  return false;
}

void SetHint(HWND edit, const wchar_t* text) { SetWindowSubclass(edit, HintProc, 2, reinterpret_cast<DWORD_PTR>(text)); }

void TrackHover(HWND button) { SetWindowSubclass(button, HoverProc, 1, 0); }

void PaintPanels(HWND parent, HDC dc, const std::vector<Panel>& panels, const std::vector<RECT>& lines, UINT dpi) {
  RECT client{};
  GetClientRect(parent, &client);
  if (ID2D1DCRenderTarget* rt = Target(dc, client)) {
    rt->BeginDraw();
    ComPtr<ID2D1SolidColorBrush> b;
    rt->CreateSolidColorBrush(Col(0), &b);
    for (const Panel& p : panels) {
      const float r = p.radius * dpi / 96.f;
      const auto rr = D2D1::RoundedRect(D2D1::RectF(p.r.left + 0.5f, p.r.top + 0.5f, p.r.right - 0.5f, p.r.bottom - 0.5f), r, r);
      b->SetColor(Col(p.fill));
      rt->FillRoundedRectangle(rr, b.Get());
      b->SetColor(Col(p.edge));
      rt->DrawRoundedRectangle(rr, b.Get(), 1.f);
    }
    rt->EndDraw();
  }
  HBRUSH line = CreateSolidBrush(Rgb(GroupEdge));
  for (const RECT& l : lines) FillRect(dc, &l, line);
  DeleteObject(line);
}

void DrawSegment(const DRAWITEMSTRUCT* d, const Segment& s, HFONT font, HFONT strong, UINT dpi) {
  const HFONT f = s.on ? strong : font;
  wchar_t text[64] = L"";
  GetWindowTextW(d->hwndItem, text, 64);
  HGDIOBJ of = SelectObject(d->hDC, f);
  SIZE sz{};
  GetTextExtentPoint32W(d->hDC, text, lstrlenW(text), &sz);
  SelectObject(d->hDC, of);
  const float u = dpi / 96.f, mark = s.bars ? 16 * u : s.dot ? 11 * u : 0;
  const float x = (d->rcItem.right - d->rcItem.left - sz.cx - mark) / 2;
  if (Canvas c(d->hDC, d->rcItem, theme::base::Field); c) {
    const float r = 6 * u;
    if (s.on) c.Fill(0.5f, r, 0x30374B), c.Edge(0.5f, r, 0x454D66);
    else if (Hot(d->hwndItem)) c.Fill(0.5f, r, theme::White, 0.05f);
    if (Focused(d)) c.Edge(0.75f, r, theme::Accent, 0.9f, 1.5f);
    if (s.bars) {
      for (int k = 0; k < 3; ++k) {
        const float h = (4 + 2.5f * k) * u, bx = x + k * 3.8f * u, base = c.h / 2 + 4.5f * u;
        c.b->SetColor(Col(k < s.bars ? s.barsCol : theme::TextSecondary, k < s.bars ? 1.f : 0.28f));
        c.rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx, base - h, bx + 2.6f * u, base), 0.8f * u, 0.8f * u), c.b.Get());
      }
    } else if (s.dot) {
      c.Dot(x + 3 * u, c.h / 2 + 0.5f, 2.8f * u, s.dot);
    }
  }
  RECT r = d->rcItem;
  r.left += static_cast<int>(x + mark);
  r.right = r.left + sz.cx + 2;
  Words(d, r, f, s.on || Hot(d->hwndItem) ? theme::TextPrimary : theme::TextSecondary, DT_LEFT);
}

void DrawChip(const DRAWITEMSTRUCT* d, bool on, HFONT font, uint32_t bg, UINT dpi) {
  const bool hot = Hot(d->hwndItem);
  if (Canvas c(d->hDC, d->rcItem, bg); c) {
    const float r = 6 * dpi / 96.f;
    c.Fill(0.5f, r, on ? theme::base::Cyan : theme::White, on ? 0.14f : hot ? 0.08f : 0.035f);
    c.Edge(0.5f, r, on ? theme::base::Cyan : theme::White, on ? 0.55f : 0.09f);
    if (Focused(d)) c.Edge(0.75f, r, theme::Accent, 0.9f, 1.5f);
  }
  Words(d, d->rcItem, font, on ? theme::base::Cyan : hot ? theme::TextPrimary : theme::TextSecondary, DT_CENTER);
}

// A pill that fills cyan, with the knob on the right, when on.
void DrawSwitch(const DRAWITEMSTRUCT* d, bool on, uint32_t bg, UINT dpi) {
  Canvas c(d->hDC, d->rcItem, bg);
  if (!c) return;
  const float u = dpi / 96.f, in = 2 * u, r = c.h / 2 - in;
  const bool hot = Hot(d->hwndItem);
  if (on) {
    c.Fill(in, r, theme::base::Cyan, hot ? 1.f : 0.92f);
  } else {
    c.Fill(in, r, theme::White, hot ? 0.16f : 0.1f);
    c.Edge(in, r, theme::White, 0.2f);
  }
  if (Focused(d)) c.Edge(0.75f, c.h / 2 - 0.75f, theme::Accent, 0.9f, 1.5f);
  c.Dot(on ? c.w - in - r : in + r, c.h / 2, r - 2.4f * u, on ? theme::OnAccent : theme::TextSecondary);
}

void DrawClose(const DRAWITEMSTRUCT* d, uint32_t bg, UINT dpi) {
  Canvas c(d->hDC, d->rcItem, bg);
  if (!c) return;
  const float u = dpi / 96.f, s = 4.2f * u, x = c.w / 2, y = c.h / 2;
  const bool hot = Hot(d->hwndItem);
  if (hot) c.Fill(1, 6 * u, theme::White, d->itemState & ODS_SELECTED ? 0.16f : 0.09f);
  if (Focused(d)) c.Edge(1, 6 * u, theme::Accent, 0.9f, 1.5f);
  const uint32_t col = hot ? theme::TextPrimary : theme::TextSecondary;
  c.Line(x - s, y - s, x + s, y + s, col, 1.2f * u);
  c.Line(x - s, y + s, x + s, y - s, col, 1.2f * u);
}

void DrawPicker(const DRAWITEMSTRUCT* d, HFONT font, uint32_t bg, UINT dpi) {
  const float u = dpi / 96.f;
  if (Canvas c(d->hDC, d->rcItem, bg); c) {
    c.Fill(0.5f, 7 * u, theme::base::Field);
    if (Hot(d->hwndItem)) c.Fill(0.5f, 7 * u, theme::White, 0.04f);
    c.Edge(0.5f, 7 * u, Focused(d) ? theme::Accent : theme::White, Focused(d) ? 0.75f : 0.1f);
    const float x = c.w - 14 * u, y = c.h / 2;
    c.Line(x - 3.6f * u, y - 1.8f * u, x, y + 1.8f * u, theme::TextSecondary, 1.3f * u);
    c.Line(x, y + 1.8f * u, x + 3.6f * u, y - 1.8f * u, theme::TextSecondary, 1.3f * u);
  }
  RECT r = d->rcItem;
  r.left += Px(9, dpi);
  r.right -= Px(26, dpi);
  Words(d, r, font, theme::TextPrimary, DT_LEFT);
}

void EnableDarkMenus() {
  // uxtheme's SetPreferredAppMode (ordinal 135) and FlushMenuThemes (136): not in the SDK headers, but
  // they are how Windows' own apps get dark menus. Missing on old builds: then menus stay light.
  HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!ux) return;
  using SetMode = int(WINAPI*)(int);
  using Flush = void(WINAPI*)();
  auto setMode = reinterpret_cast<SetMode>(GetProcAddress(ux, MAKEINTRESOURCEA(135)));
  auto flush = reinterpret_cast<Flush>(GetProcAddress(ux, MAKEINTRESOURCEA(136)));
  if (setMode) setMode(2 /*ForceDark*/);
  if (flush) flush();
}

void DrawButton(const DRAWITEMSTRUCT* d, Button kind, HFONT font, uint32_t bg, UINT dpi) {
  const RECT rc = d->rcItem;
  const bool pressed = d->itemState & ODS_SELECTED, focus = (d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT);
  const bool disabled = d->itemState & ODS_DISABLED;
  const float w = static_cast<float>(rc.right - rc.left), h = static_cast<float>(rc.bottom - rc.top);
  const float r = std::min(h / 2.f - 1.f, static_cast<float>(Px(7, dpi)));
  const bool hot = !disabled && Hot(d->hwndItem);
  if (ID2D1DCRenderTarget* rt = Target(d->hDC, rc)) {
    rt->BeginDraw();
    rt->Clear(Col(bg));
    ComPtr<ID2D1SolidColorBrush> b;
    rt->CreateSolidColorBrush(Col(bg), &b);
    const D2D1_ROUNDED_RECT body = D2D1::RoundedRect(D2D1::RectF(1.5f, 1.5f, w - 1.5f, h - 1.5f), r, r);
    switch (kind) {
      case Button::Primary:
        b->SetColor(Col(theme::Accent, disabled ? 0.35f : pressed ? 0.8f : hot ? 1.f : 0.93f));
        rt->FillRoundedRectangle(body, b.Get());
        break;
      case Button::Secondary:
        b->SetColor(Col(pressed ? theme::base::Field : hot ? 0x2C3347 : theme::base::Card));
        rt->FillRoundedRectangle(body, b.Get());
        b->SetColor(Col(theme::base::CardEdge));
        rt->DrawRoundedRectangle(body, b.Get(), 1.f);
        break;
      case Button::Danger:
        if (pressed || focus || hot) {
          b->SetColor(Col(theme::Overdue, pressed ? 0.16f : 0.08f));
          rt->FillRoundedRectangle(body, b.Get());
        }
        break;
    }
    if (focus) {
      b->SetColor(Col(kind == Button::Danger ? theme::Overdue : theme::Accent, 0.9f));
      rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.75f, 0.75f, w - 0.75f, h - 0.75f), r + 0.75f, r + 0.75f),
                               b.Get(), 1.5f);
    }
    rt->EndDraw();
  }
  wchar_t text[128] = L"";
  GetWindowTextW(d->hwndItem, text, 128);
  const uint32_t tc = disabled                  ? theme::TextTertiary
                      : kind == Button::Primary ? theme::OnAccent
                      : kind == Button::Danger  ? theme::Overdue
                                                : theme::TextPrimary;
  SetBkMode(d->hDC, TRANSPARENT);
  SetTextColor(d->hDC, Rgb(tc));
  HGDIOBJ of = SelectObject(d->hDC, font);
  RECT tr = rc;
  if (pressed) OffsetRect(&tr, 0, 1);
  DrawTextW(d->hDC, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(d->hDC, of);
}

// A slider in Pebble's colours: a thin track filled in cyan up to a round thumb.
LRESULT DrawSlider(NMCUSTOMDRAW* cd, uint32_t bg, UINT dpi) {
  if (cd->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
  const HWND slider = cd->hdr.hwndFrom;
  RECT rc;
  GetClientRect(slider, &rc);
  RECT ch{}, th{};
  SendMessageW(slider, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&ch));
  SendMessageW(slider, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&th));
  ID2D1DCRenderTarget* rt = Target(cd->hdc, rc);
  if (!rt) return CDRF_DODEFAULT;
  rt->BeginDraw();
  const bool enabled = IsWindowEnabled(slider);
  const bool focus = GetFocus() == slider;
  ComPtr<ID2D1SolidColorBrush> b;
  rt->CreateSolidColorBrush(Col(bg), &b);
  rt->Clear(Col(bg));
  const float cy = (rc.top + rc.bottom) / 2.f, left = static_cast<float>(ch.left + 2), right = static_cast<float>(ch.right - 2);
  const float tx = enabled ? (th.left + th.right) / 2.f : right;
  const float h = static_cast<float>(Px(3, dpi)), r = static_cast<float>(Px(7, dpi));
  b->SetColor(Col(theme::base::CardEdge));
  rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, cy - h / 2, right, cy + h / 2), h / 2, h / 2), b.Get());
  b->SetColor(Col(enabled ? theme::base::Cyan : theme::TextTertiary));
  rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, cy - h / 2, tx, cy + h / 2), h / 2, h / 2), b.Get());
  if (focus) {
    b->SetColor(Col(theme::Accent, 0.9f));
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(tx, cy), r + Px(3, dpi), r + Px(3, dpi)), b.Get(), static_cast<float>(Px(1.5f, dpi)));
  }
  b->SetColor(Col(enabled ? theme::TextPrimary : theme::TextSecondary));
  rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tx, cy), r, r), b.Get());
  b->SetColor(Col(enabled ? theme::CyanDeep : theme::base::CardEdge));
  rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tx, cy), r * 0.38f, r * 0.38f), b.Get());
  rt->EndDraw();
  return CDRF_SKIPDEFAULT;
}

RECT FieldInset(RECT f, UINT dpi) {
  return RECT{f.left + Px(kInsetX, dpi), f.top + Px(kInsetY, dpi), f.right - Px(kInsetX, dpi), f.bottom - Px(kInsetY, dpi)};
}

RECT FieldFrame(HWND field, UINT dpi) {
  RECT r{};
  GetWindowRect(field, &r);
  MapWindowPoints(nullptr, GetParent(field), reinterpret_cast<POINT*>(&r), 2);
  return RECT{r.left - Px(kInsetX, dpi), r.top - Px(kInsetY, dpi), r.right + Px(kInsetX, dpi), r.bottom + Px(kInsetY, dpi)};
}

void PaintFields(HWND parent, HDC dc, std::initializer_list<HWND> fields, UINT dpi, HWND quiet) {
  RECT client{};
  GetClientRect(parent, &client);
  ID2D1DCRenderTarget* rt = Target(dc, client);
  if (!rt) return;
  rt->BeginDraw();
  ComPtr<ID2D1SolidColorBrush> b;
  rt->CreateSolidColorBrush(Col(theme::base::Field), &b);
  const HWND focus = GetFocus();
  for (HWND f : fields) {
    if (!f || !IsWindowVisible(f)) continue;
    if (f == quiet && focus != f) continue;
    const RECT fr = FieldFrame(f, dpi);
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
        D2D1::RectF(fr.left + 0.5f, fr.top + 0.5f, fr.right - 0.5f, fr.bottom - 0.5f), static_cast<float>(Px(7, dpi)), static_cast<float>(Px(7, dpi)));
    const bool on = IsWindowEnabled(f);
    b->SetColor(Col(on ? theme::base::Field : FieldOff));
    rt->FillRoundedRectangle(rr, b.Get());
    const bool focused = focus == f;
    b->SetColor(focused ? Col(theme::Accent, 0.75f) : Col(0xFFFFFF, on ? 0.10f : 0.05f));
    rt->DrawRoundedRectangle(rr, b.Get(), focused ? 1.3f : 1.f);
  }
  rt->EndDraw();
}

}  // namespace pebble::darkui
