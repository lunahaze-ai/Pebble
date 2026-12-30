#include "MiniPlayer.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "../ui/Icons.h"
#include "../ui/Theme.h"

namespace pebble {

namespace {
constexpr UINT_PTR kTick = 1;
constexpr UINT kTickMs = 125;  // the bars and the line move this often, only while a song sounds
constexpr float kButtonW = 40, kButtonR = 15;  // the same size as + and voice
constexpr UINT kRingMs = 1000;  // the button's ring needs no more
}  // namespace

MiniPlayer::~MiniPlayer() {
  Close();
  if (dc_) {
    if (old_) SelectObject(dc_, old_);
    if (dib_) DeleteObject(dib_);
    DeleteDC(dc_);
  }
}

void MiniPlayer::Close() {
  if (hwnd_) DestroyWindow(hwnd_);
  hwnd_ = nullptr;
}

bool MiniPlayer::Create() {
  if (hwnd_) return true;
  if (blocked_) return false;
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSEXW wc{sizeof(wc)};
  wc.lpfnWndProc = Proc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = L"PebbleMini";
  RegisterClassExW(&wc);
  hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"Pebble",
                          WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, this);
  if (!hwnd_) return false;
  SetPrivate(true);  // before it is ever visible
  if (!Private() || !gfx_.Init()) {  // Windows can't leave it out (before 10, 2004): nothing, rather than something that shows
    blocked_ = true;
    Close();
    return false;
  }
  return true;
}

void MiniPlayer::SetPrivate(bool on) {
  if (hwnd_) SetWindowDisplayAffinity(hwnd_, on ? 0x11 /*WDA_EXCLUDEFROMCAPTURE*/ : WDA_NONE);
}

bool MiniPlayer::Private() const {
  DWORD a = 0;
  return hwnd_ && GetWindowDisplayAffinity(hwnd_, &a) && a == 0x11;
}

void MiniPlayer::Show(const MiniLook& look) {
  if (look.alpha <= 0.004f || (!look.button && look.w < 80)) return Hide();
  if (!Create()) return;
  look_ = look;
  if (look_.button) look_.right = true, look_.w = kButtonW;
  Draw();
  if (!IsWindowVisible(hwnd_)) {
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    Raise();
  }
  const bool tick = look_.playing && !look_.still;
  if (tick != ticking_) {
    ticking_ = tick;
    if (tick) SetTimer(hwnd_, kTick, look_.button ? kRingMs : kTickMs, nullptr);
    else KillTimer(hwnd_, kTick);
  }
}

void MiniPlayer::Hide() {
  if (!hwnd_) return;
  if (ticking_) KillTimer(hwnd_, kTick);
  ticking_ = false;
  over_ = down_ = Part::None;
  if (IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_HIDE);
}

void MiniPlayer::Raise() {
  if (Visible()) SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

float MiniPlayer::X(float d) const { return look_.right ? d : look_.w - d; }

void MiniPlayer::Draw() {
  const float s = look_.scale, W = look_.w, H = kH;
  pw_ = static_cast<int>(std::ceil(W * s));
  ph_ = static_cast<int>(std::ceil(H * s));
  if (!dc_) dc_ = CreateCompatibleDC(nullptr);
  if (!dib_ || pw_ > dibW_ || ph_ > dibH_) {
    if (dib_) {
      SelectObject(dc_, old_);
      DeleteObject(dib_);
    }
    dibW_ = std::max(pw_, dibW_), dibH_ = std::max(ph_, dibH_);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), dibW_, -dibH_, 1, 32, BI_RGB};
    void* bits = nullptr;
    dib_ = CreateDIBSection(dc_, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib_) return;
    old_ = SelectObject(dc_, dib_);
  }
  if (!rt_) {
    const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(gfx_.Factory()->CreateDCRenderTarget(&props, &rt_))) return;
  }
  const RECT rc{0, 0, pw_, ph_};
  rt_->BindDC(dc_, &rc);
  rt_->SetDpi(96 * s, 96 * s);
  rt_->BeginDraw();
  rt_->Clear(D2D1::ColorF(0, 0, 0, 0));
  Gfx& g = gfx_;
  g.Begin(rt_.Get());

  if (look_.button) {
    // A quiet outlined circle like +, with a plain text icon: at a glance it is just another tool, and
    // all a song adds is a thin ring around it.
    const float c = kButtonW / 2, cy = H / 2, lit = Hovered() ? 1.f : 0.f;
    g.FillCircle(c, cy, kButtonR, theme::White, 0.04f + (down_ != Part::None ? 0.1f : 0.06f * lit));
    g.StrokeCircle(c, cy, kButtonR, theme::White, 0.22f + 0.2f * lit, 1.2f);
    const float done = look_.song && progress ? std::clamp(progress(), 0.f, 1.f) : 0;
    if (done > 0.004f) ArcRing(g, c, cy, kButtonR, done, 1.8f, look_.playing ? 1.f : 0.45f);
    IconText(g, c, cy, 15, theme::TextPrimary, 0.9f + 0.1f * lit, 1.5f);
    return Present();
  }

  // A pill over the toolbar's words, in the toolbar's own colours.
  const float mid = H / 2;
  const D2D1_RECT_F pill = R(0.5f, 0.5f, W - 0.5f, H - 0.5f);
  g.FillRR(pill, 10, theme::Surface);
  g.FillRR(pill, 10, theme::White, 0.045f);
  g.StrokeRR(pill, 10, theme::White, 0.1f, 1.f);
  const float w = look_.w;
  auto glow = [&](float d, Part p) {
    if (over_ == p) g.FillCircle(X(d), mid, 14, theme::White, down_ == p ? 0.12f : 0.07f);
  };
  auto bars = [&](float cx, float cy) {
    const double t = GetTickCount64() / 1000.0;
    for (int i = 0; i < 3; ++i) {
      const float up = !look_.playing || look_.starting ? 0.1f
                       : look_.still ? 0.4f + 0.25f * i : static_cast<float>(0.55 + 0.45 * std::sin(t * (2.6 + i * 0.7) + i * 1.9));
      const float h = 2.5f + 9 * up, l = cx - 5.5f + i * 4.3f;
      g.FillRR(R(l, cy + 5.5f - h, l + 2.4f, cy + 5.5f), 1.2f, theme::Cyan, look_.playing ? 1.f : 0.55f);
    }
  };
  auto pause = [&](float d) {
    const float x = X(d);
    glow(d, Part::Pause);
    if (look_.playing) {
      for (const float l : {x - 4.6f, x + 1.6f}) g.FillRR(R(l, mid - 5.5f, l + 3, mid + 5.5f), 1.2f, theme::TextPrimary);
    } else {
      IconPlay(g, x, mid, 11, theme::TextPrimary);
    }
  };
  pause(w - 18);
  if (over_ == Part::Pause && !look_.key.empty()) {  // the key gets the room to be read
    g.Text(look_.key, Font::Small, R(std::min(X(14), X(w - 38)), 0, std::max(X(14), X(w - 38)), H), theme::TextSecondary);
    return Present();
  }
  bars(X(20), mid);
  const float x = X(w - 47);
  const uint32_t ink = over_ == Part::Next ? theme::TextPrimary : theme::TextSecondary;
  glow(w - 47, Part::Next);
  IconPlay(g, x - 1.5f, mid, 9.5f, ink);
  g.FillRR(R(x + 3.8f, mid - 4.8f, x + 5.8f, mid + 4.8f), 1, ink);
  const float a = std::min(X(33), X(w - 62)), b = std::max(X(33), X(w - 62));
  if (b - a > 12) {
    g.Text(look_.title, Font::Small, R(a, 2, b, H - 6), theme::TextPrimary);
    const float y = H - 10, done = progress ? std::clamp(progress(), 0.f, 1.f) : 0;
    g.FillRR(R(a, y, b, y + 1.5f), 0.75f, theme::White, 0.12f);
    if (done > 0) g.FillRR(R(a, y, a + (b - a) * done, y + 1.5f), 0.75f, theme::Cyan, look_.playing ? 0.9f : 0.5f);
  }
  Present();
}

void MiniPlayer::Present() {
  if (FAILED(rt_->EndDraw())) {
    rt_.Reset();
    return;
  }
  POINT at{look_.button ? look_.x - pw_ / 2 : look_.x, look_.midY - ph_ / 2}, src{0, 0};
  SIZE sz{pw_, ph_};
  BLENDFUNCTION bf{AC_SRC_OVER, 0, static_cast<BYTE>(std::lround(255 * std::clamp(look_.alpha, 0.f, 1.f))), AC_SRC_ALPHA};
  UpdateLayeredWindow(hwnd_, nullptr, &at, &sz, dc_, &src, 0, &bf, ULW_ALPHA);
}

MiniPlayer::Part MiniPlayer::Hit(int px, int py) const {
  const float s = look_.scale, x = px / s, y = py / s;
  if (look_.button) return std::hypot(x - kButtonW / 2, y - kH / 2) <= kButtonR + 2 ? Part::Open : Part::None;
  const float d = X(x);
  if (d < 0 || d > look_.w || y < 2 || y > kH - 2) return Part::None;
  if (d > look_.w - 33) return Part::Pause;
  return d > look_.w - 61 ? Part::Next : Part::Open;
}

bool MiniPlayer::Contains(POINT pt) const {
  RECT r;
  return Visible() && GetWindowRect(hwnd_, &r) && PtInRect(&r, pt) && Hit(pt.x - r.left, pt.y - r.top) != Part::None;
}

POINT MiniPlayer::PartAt(Part p) const {
  RECT r{};
  if (hwnd_) GetWindowRect(hwnd_, &r);
  const float d = look_.button ? look_.w / 2 : p == Part::Pause ? look_.w - 18 : p == Part::Next ? look_.w - 47 : 60.f;
  return {r.left + std::lround(X(d) * look_.scale), (r.top + r.bottom) / 2};
}

void MiniPlayer::Point(Part p) {
  if (p == over_) return;
  const bool was = Hovered();
  over_ = p;
  Draw();
  if (was != Hovered() && onHover) onHover();
}

LRESULT CALLBACK MiniPlayer::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* self = static_cast<MiniPlayer*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = h;
  }
  auto* self = reinterpret_cast<MiniPlayer*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (msg == WM_NCDESTROY) SetWindowLongPtrW(h, GWLP_USERDATA, 0);
  return self ? self->Handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT MiniPlayer::Handle(UINT msg, WPARAM wp, LPARAM lp) {
  const auto at = [&] { return Hit(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); };
  switch (msg) {
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&t);
      }
      Point(at());
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      down_ = Part::None;
      Point(Part::None);
      return 0;
    case WM_LBUTTONDOWN:
      down_ = at();
      Draw();
      return 0;
    case WM_LBUTTONUP: {
      const Part p = at(), was = down_;
      down_ = Part::None;
      Draw();
      if (p != was) return 0;
      if (p == Part::Open && onOpen) onOpen();
      if (p == Part::Pause && onToggle) onToggle();
      if (p == Part::Next && onNext) onNext();
      return 0;
    }
    case WM_RBUTTONUP:
      if (onMenu) onMenu();
      return 0;
    case WM_TIMER:
      if (wp == kTick) Draw();
      return 0;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace pebble
