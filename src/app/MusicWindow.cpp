#include "MusicWindow.h"

#include <commctrl.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <thread>

#include "../ui/Theme.h"
#include "DarkUi.h"

using Microsoft::WRL::ComPtr;

namespace pebble {

namespace {

constexpr wchar_t kClass[] = L"PebbleMusic";
constexpr UINT WM_APP_SONGS = WM_APP + 1;   // lp: SongResult* (receiver deletes)
constexpr UINT WM_APP_PLAYER = WM_APP + 2;  // wp: Player::Event, lp: which song
constexpr UINT_PTR kTimerLoad = 1, kTimerMove = 2, kTimerPlay = 3;
constexpr UINT kLoadMs = 25000;  // a song that hasn't started by then is skipped

// A miniature: narrower than the list beside it, and one line for everything. All text starts on the
// same left edge (kPad); rows and buttons are at least 24 high, so they stay easy to hit.
constexpr float kW = 228, kPad = 14, kInset = 6;  // kInset: from a control's edge to its text
constexpr float kPromptH = 34, kMoodH = 24, kRowH = 26, kRows = 5, kPeek = 13, kBarH = 28;
constexpr float kText = 12.f, kSmall = 11.f;
constexpr uint32_t kTitle = 0xD3D7E3;  // a song at rest: a step back from the tasks beside it
constexpr uint32_t kQuiet = 0x8C93AB;  // the faintest text: still over 4.5:1 on Pebble's surface
constexpr int kIdMood = 301 /*301..304*/, kIdList = 310, kIdPlay = 311, kIdNext = 312, kIdVolume = 313, kIdGo = 314;

COLORREF Rgb(uint32_t c) { return RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }
D2D1_COLOR_F Col(uint32_t c, float a = 1.f) {
  return D2D1::ColorF(((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, a);
}

uint32_t Mix(uint32_t a, uint32_t b) { return ((a & 0xFEFEFE) >> 1) + ((b & 0xFEFEFE) >> 1); }

IDWriteFactory* Write() {
  static ComPtr<IDWriteFactory> f;
  if (!f) DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(f.GetAddressOf()));
  return f.Get();
}

ComPtr<IDWriteTextLayout> TextLayout(const std::wstring& t, float px, bool strong, float w, float h) {
  static std::map<std::pair<int, bool>, ComPtr<IDWriteTextFormat>> formats;
  ComPtr<IDWriteTextLayout> l;
  if (!Write()) return l;
  auto& f = formats[{static_cast<int>(std::lround(px * 4)), strong}];
  if (!f) {
    if (FAILED(Write()->CreateTextFormat(L"Segoe UI Variable Text", nullptr, strong ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, px, L"", &f)))
      return l;
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    ComPtr<IDWriteInlineObject> dots;
    const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    if (SUCCEEDED(Write()->CreateEllipsisTrimmingSign(f.Get(), &dots))) f->SetTrimming(&trim, dots.Get());
  }
  Write()->CreateTextLayout(t.c_str(), static_cast<UINT32>(t.size()), f.Get(), std::max(0.f, w), h, &l);
  return l;
}

float TextWidth(const std::wstring& t, float px) {
  DWRITE_TEXT_METRICS m{};
  if (auto l = TextLayout(t, px, false, 4000, 100)) l->GetMetrics(&m);
  return m.widthIncludingTrailingWhitespace;
}

// One flicker-free drawing pass over a rectangle of a DC, cleared to the popover's surface.
struct Paint {
  ID2D1DCRenderTarget* rt;
  ComPtr<ID2D1SolidColorBrush> b;
  float w, h;
  Paint(HDC dc, const RECT& rc, uint32_t bg)
      : rt(darkui::Target(dc, rc)), w(static_cast<float>(rc.right - rc.left)), h(static_cast<float>(rc.bottom - rc.top)) {
    if (!rt) return;
    rt->BeginDraw();
    rt->Clear(Col(bg));
    rt->CreateSolidColorBrush(Col(bg), &b);
  }
  ~Paint() {
    if (rt) rt->EndDraw();
  }
  explicit operator bool() const { return rt && b; }
  ID2D1SolidColorBrush* Ink(uint32_t c, float a = 1.f) {
    b->SetColor(Col(c, a));
    return b.Get();
  }
  void Text(const std::wstring& t, float px, uint32_t c, float x, float right, bool trailing = false, float a = 1.f) {
    auto l = TextLayout(t, px, false, right - x, h);
    if (!l) return;
    if (trailing) l->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    rt->DrawTextLayout({x, 0}, l.Get(), Ink(c, a), static_cast<D2D1_DRAW_TEXT_OPTIONS>(D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT));
  }
  void Round(float x, float y, float right, float bottom, float r, uint32_t c, float a) {
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, right, bottom), r, r), Ink(c, a));
  }
  // Raised a touch when pointed at; outlined when reached with the keyboard.
  void Back(bool hot, bool pressed, bool focus, float r) {
    if (hot || pressed) Round(0, 0, w, h, r, theme::White, pressed ? 0.09f : 0.05f);
    if (focus) rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(.75f, .75f, w - .75f, h - .75f), r, r), Ink(theme::Accent, .9f), 1.5f);
  }
  // A filled triangle pointing right, with softened corners.
  void Triangle(float cx, float cy, float s, uint32_t c) {
    static ComPtr<ID2D1StrokeStyle> soft;
    ComPtr<ID2D1Factory> f;
    rt->GetFactory(&f);
    if (!soft) {
      auto p = D2D1::StrokeStyleProperties();
      p.lineJoin = D2D1_LINE_JOIN_ROUND;
      f->CreateStrokeStyle(p, nullptr, 0, &soft);
    }
    ComPtr<ID2D1PathGeometry> g;
    ComPtr<ID2D1GeometrySink> k;
    if (FAILED(f->CreatePathGeometry(&g)) || FAILED(g->Open(&k))) return;
    k->BeginFigure({cx - s * .36f, cy - s * .46f}, D2D1_FIGURE_BEGIN_FILLED);
    k->AddLine({cx + s * .46f, cy});
    k->AddLine({cx - s * .36f, cy + s * .46f});
    k->EndFigure(D2D1_FIGURE_END_CLOSED);
    k->Close();
    rt->FillGeometry(g.Get(), Ink(c));
    rt->DrawGeometry(g.Get(), Ink(c), s * .16f, soft.Get());
  }
};

bool KeyFocus(const DRAWITEMSTRUCT* d) { return (d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT); }

}  // namespace

MusicWindow::~MusicWindow() {
  if (call_) call_->Cancel();
  player_.SetTarget(nullptr, 0);
  if (hwnd_) DestroyWindow(hwnd_);
  if (font_) DeleteObject(font_);
  if (bg_) DeleteObject(bg_);
}

int MusicWindow::Px(float dip) const { return static_cast<int>(std::lround(dip * dpi_ / 96.f)); }

void MusicWindow::Show(HWND owner, POINT corner, bool dockedRight, bool up) {
  if (!hwnd_) Create(owner);
  if (!hwnd_) return;
  if (const UINT dpi = GetDpiForWindow(owner); dpi != dpi_) {
    dpi_ = dpi;
    MakeFonts();
  }
  // Pebble's surface as it looks right now, tuned to what is behind it.
  if (bg_) DeleteObject(bg_);
  surface_ = theme::Surface;
  bg_ = CreateSolidBrush(Rgb(surface_));
  const COLORREF edge = Rgb(Mix(theme::CardEdge, surface_));
  DwmSetWindowAttribute(hwnd_, 34 /*DWMWA_BORDER_COLOR*/, &edge, sizeof(edge));
  SendMessageW(hwnd_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);  // outlines come with the keyboard
  at_ = corner;
  dockedRight_ = dockedRight;
  up_ = up;
  SetPrivate(true);  // before it is ever visible
  if (!Private()) return;
  alpha_ = Still() ? 1.f : 0.f;
  height_ = 0;  // opens at its full height
  Layout();
  if (offline) {
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  } else {
    before_ = GetForegroundWindow();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(edit_);
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    if (songs_.empty() && !searching_) Search(SongPresets()[0].name);  // something popular to start from
  }
  Changed();
}

// The window stays on your screen; captures show what is behind it. Windows before 10 (2004) can't leave
// a window out, so there it is blacked out instead.
void MusicWindow::SetPrivate(bool on) {
  if (!hwnd_) return;
  if (!on) SetWindowDisplayAffinity(hwnd_, WDA_NONE);
  else if (!SetWindowDisplayAffinity(hwnd_, 0x11 /*WDA_EXCLUDEFROMCAPTURE*/)) SetWindowDisplayAffinity(hwnd_, WDA_MONITOR);
}

bool MusicWindow::Private() const {
  DWORD a = WDA_NONE;
  return hwnd_ && GetWindowDisplayAffinity(hwnd_, &a) && a != WDA_NONE;
}

void MusicWindow::Hide(bool giveFocusBack) {
  if (!Visible()) return;
  ShowWindow(hwnd_, SW_HIDE);
  if (giveFocusBack && before_ && IsWindow(before_)) SetForegroundWindow(before_);
  before_ = nullptr;
  Changed();
  if (onHide) onHide();
}

void MusicWindow::Changed() {
  if (hwnd_) {
    SetWindowTextW(play_, Playing() ? L"Pause" : L"Play");
    ShowNow();
    InvalidateRect(play_, nullptr, FALSE);
    InvalidateRect(list_, nullptr, FALSE);
    InvalidateRect(hwnd_, nullptr, FALSE);
    // The bars and the time move only while there is someone to see them.
    if (Visible() && Playing()) SetTimer(hwnd_, kTimerPlay, Still() ? 1000 : 90, nullptr);
    else KillTimer(hwnd_, kTimerPlay);
    Move();
  }
  if (onChange) onChange();
}

int MusicWindow::ListedNow() const {
  for (size_t i = 0; i < songs_.size(); ++i)
    if (songs_[i].id == current_.id) return static_cast<int>(i);
  return -1;
}

// Beside the controls: how far along the song is. Its name is already lit in the list above; when
// another list has taken its place, the name goes here instead.
void MusicWindow::ShowNow() {
  std::wstring t;
  if (starting_ && Playing()) t = L"Starting\u2026";
  else if (HasSong() && ListedNow() < 0) t = current_.title;
  else if (HasSong()) t = SongLength(static_cast<int>(At()));
  wchar_t was[200] = L"";
  GetWindowTextW(now_, was, 200);
  if (t == was) return;
  SetWindowTextW(now_, t.c_str());
  InvalidateRect(now_, nullptr, FALSE);
}

double MusicWindow::At() const { return offline ? current_.seconds * 0.35 : starting_ ? 0 : player_.Position(); }

void MusicWindow::Create(HWND owner) {
  HINSTANCE inst = GetModuleHandleW(nullptr);
  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    registered = true;
  }
  INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES};
  InitCommonControlsEx(&icc);
  dpi_ = GetDpiForWindow(owner);
  // A popover, like a menu: no taskbar button, not in Alt+Tab, and just "Pebble" by name.
  hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_CONTROLPARENT | WS_EX_LAYERED, kClass, L"Pebble",
                          WS_POPUP | WS_CLIPCHILDREN, 0, 0, 10, 10, owner, nullptr, inst, this);
  if (!hwnd_) return;
  const DWORD round = 2 /*DWMWCP_ROUND*/;
  DwmSetWindowAttribute(hwnd_, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof(round));

  auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD st, int id) {
    return CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | st, 0, 0, 10, 10, hwnd_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
  };
  edit_ = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 0);
  SendMessageW(edit_, EM_LIMITTEXT, kMaxSongPrompt, 0);
  SetWindowTheme(edit_, L"DarkMode_CFD", nullptr);
  go_ = make(L"BUTTON", L"Find songs", WS_TABSTOP | BS_OWNERDRAW, kIdGo);
  for (int i = 0; i < 4; ++i) {
    std::wstring name = SongPresets()[i].name;
    if (const size_t amp = name.find(L'&'); amp != std::wstring::npos) name.insert(amp, 1, L'&');  // else "R&B" makes B a shortcut
    moods_[i] = make(L"BUTTON", name.c_str(), WS_TABSTOP | BS_OWNERDRAW, kIdMood + i);
  }
  statusLabel_ = make(L"STATIC", L"", SS_OWNERDRAW, 0);
  list_ = make(L"LISTBOX", L"Songs", WS_TABSTOP | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT, kIdList);
  play_ = make(L"BUTTON", L"Play", WS_TABSTOP | BS_OWNERDRAW, kIdPlay);
  next_ = make(L"BUTTON", L"Next song", WS_TABSTOP | BS_OWNERDRAW, kIdNext);
  now_ = make(L"STATIC", L"", SS_OWNERDRAW, 0);
  slider_ = make(TRACKBAR_CLASSW, L"Volume", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS | TBS_BOTH, kIdVolume);
  for (HWND h : {edit_, go_, moods_[0], moods_[1], moods_[2], moods_[3], list_, play_, next_, slider_})
    SetWindowSubclass(h, ChildProc, 1, reinterpret_cast<DWORD_PTR>(this));
  SendMessageW(slider_, TBM_SETRANGE, FALSE, MAKELPARAM(0, 100));
  SendMessageW(slider_, TBM_SETLINESIZE, 0, 5);
  SendMessageW(slider_, TBM_SETPAGESIZE, 0, 10);
  SendMessageW(slider_, TBM_SETPOS, TRUE, volume);
  player_.SetTarget(hwnd_, WM_APP_PLAYER);
  player_.SetVolume(volume / 100.0);
  MakeFonts();
}

void MusicWindow::MakeFonts() {
  if (font_) DeleteObject(font_);
  font_ = CreateFontW(-Px(12.5f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                      CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Text");
  SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
  SendMessageW(edit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
  SendMessageW(list_, LB_SETITEMHEIGHT, 0, Px(kRowH));
}

// As tall as what it holds: the prompt and the moods at first, then the songs, then the controls.
void MusicWindow::Layout() {
  if (!hwnd_) return;
  auto place = [&](HWND h, bool show, float x, float y, float w, float hgt) {
    SetWindowPos(h, nullptr, Px(x), Px(y), Px(w), Px(hgt), SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(h, show ? SW_SHOWNA : SW_HIDE);
  };
  place(edit_, true, kPad, 9, kW - kPad - 36, 18);
  place(go_, CanGo(), kW - 32, 5, 24, 24);
  float y = kPromptH + 4, x = kPad - kInset;
  for (int i = 0; i < 4; ++i) {
    const float w = std::ceil(TextWidth(SongPresets()[i].name, kText)) + 2 * kInset;
    place(moods_[i], true, x, y, w, kMoodH);
    x += w + 2;
  }
  y += kMoodH + 4;
  place(statusLabel_, !status_.empty(), kPad, y, kW - 2 * kPad, 20);
  if (!status_.empty()) y += 22;
  const float n = static_cast<float>(songs_.size());
  const float listH = n > kRows ? kRowH * kRows + kPeek : kRowH * n;  // half a row more says there is more
  place(list_, n > 0, kPad - kInset, y, kW - 2 * (kPad - kInset), listH);
  if (n > 0) y += listH;
  const bool bar = HasSong();
  lineY_ = bar ? y + 5 : 0;
  if (bar) y += 9;
  place(play_, bar, kPad - kInset, y, 26, 24);
  place(next_, bar, kPad - kInset + 28, y, 26, 24);
  place(now_, bar, kPad + 54, y, 76, 24);
  place(slider_, bar, kW - kPad - 58, y, 60, 24);
  if (bar) y += kBarH;
  target_ = Px(y + 5);
  if (!height_ || Still() || !Visible()) height_ = static_cast<float>(target_);
  InvalidateRect(hwnd_, nullptr, FALSE);
  Place();
  Move();
}

// Where it sits now: its corner beside Pebble, kept on the screen, sliding the last few pixels in.
void MusicWindow::Place() {
  const int w = Px(kW), h = static_cast<int>(std::lround(height_));
  const int left = dockedRight_ ? at_.x - w : at_.x;
  const int top = up_ ? at_.y - target_ : at_.y;
  RECT at{left, top, left + w, top + target_};
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(MonitorFromRect(&at, MONITOR_DEFAULTTONEAREST), &mi);
  const int x = std::clamp(at.left, mi.rcWork.left, std::max(mi.rcWork.left, mi.rcWork.right - w));
  const int y = (up_ ? target_ - h : 0) + std::clamp(at.top, mi.rcWork.top, std::max(mi.rcWork.top, mi.rcWork.bottom - target_));
  const int slide = static_cast<int>(std::lround((1 - alpha_) * Px(8))) * (dockedRight_ ? 1 : -1);
  SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(std::lround(alpha_ * 255)), LWA_ALPHA);
  SetWindowPos(hwnd_, nullptr, x + slide, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Frames are drawn only while something moves: opening, growing, or the line that shimmers during a search.
void MusicWindow::Move() {
  const bool want = Visible() && !Still() && (alpha_ < 1 || height_ != target_ || searching_);
  if (want == moving_) return;
  moving_ = want;
  if (want) SetTimer(hwnd_, kTimerMove, 15, nullptr);
  else KillTimer(hwnd_, kTimerMove);
}

void MusicWindow::OnMove() {
  if (alpha_ < 1 || height_ != target_) {
    alpha_ = alpha_ > 0.98f ? 1.f : alpha_ + (1 - alpha_) * 0.24f;
    height_ = std::abs(target_ - height_) < 1 ? static_cast<float>(target_) : height_ + (target_ - height_) * 0.26f;
    Place();
  }
  if (searching_) {
    RECT l{0, Px(kPromptH) - 1, Px(kW), Px(kPromptH) + Px(2)};
    InvalidateRect(hwnd_, &l, FALSE);
  }
  Move();
}

bool MusicWindow::CanGo() const {
  if (!edit_ || searching_) return false;
  const std::wstring t = Prompt();
  return t.find_first_not_of(L" \t") != std::wstring::npos && t != asked_;
}

std::wstring MusicWindow::Prompt() const {
  wchar_t t[kMaxSongPrompt + 1] = L"";
  GetWindowTextW(edit_, t, static_cast<int>(std::size(t)));
  return t;
}

void MusicWindow::SetStatus(const std::wstring& text, bool problem) {
  status_ = text;
  problem_ = problem;
  if (!statusLabel_) return;
  SetWindowTextW(statusLabel_, text.c_str());
  InvalidateRect(statusLabel_, nullptr, FALSE);
}

void MusicWindow::Search(const std::wstring& prompt) {
  if (prompt.find_first_not_of(L" \t") == std::wstring::npos) return;
  if (call_) call_->Cancel();  // only the latest wish counts
  call_ = std::make_shared<ClaudeCall>();
  searching_ = true;
  asked_ = prompt;
  SetStatus(L"");
  Layout();
  for (HWND m : moods_) InvalidateRect(m, nullptr, FALSE);
  const int id = ++searchId_;
  if (offline) return;
  std::thread([target = hwnd_, id, call = call_, prompt, ai = useAi, exe = claudeExe] {
    auto* r = new SongResult(FindSongs(prompt, ai, exe, *call));
    r->id = id;
    if (!PostMessageW(target, WM_APP_SONGS, 0, reinterpret_cast<LPARAM>(r))) delete r;
  }).detach();
}

void MusicWindow::ShowSongs(const SongResult& r) {
  searching_ = false;
  if (r.offline || r.songs.empty()) asked_.clear();  // the same words may be tried again
  if (r.offline) {
    SetStatus(L"Can\u2019t reach the music. Try again.", true);
  } else if (r.songs.empty()) {
    SetStatus(L"Nothing found. Try other words.", true);
  } else {
    songs_ = r.songs;
    hover_ = -1;
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    for (const Song& s : songs_)
      SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>((s.title + L", " + s.artist + L", " + SongLength(s.seconds)).c_str()));
    SetStatus(r.aiError != AiError::None && r.aiError != AiError::Cancelled ? L"Matched without Claude" : L"");
  }
  Layout();
  Changed();
}

void MusicWindow::PlayAt(int i) {
  if (i < 0 || i >= static_cast<int>(songs_.size())) return;
  if (songs_[i].id == current_.id) return TogglePlay();
  queue_ = songs_;
  queueAt_ = i;
  failed_ = 0;
  Start(queue_[queueAt_]);
}

void MusicWindow::Start(const Song& s) {
  const bool bar = HasSong();
  current_ = s;
  paused_ = false;
  starting_ = !offline;
  if (!offline && !held_) {
    playing_ = player_.Play(SongStreamUrl(s.id));
    if (!playing_) {
      current_ = {};
      SetStatus(L"Windows can\u2019t play music here.", true);
    } else {
      SetTimer(hwnd_, kTimerLoad, kLoadMs, nullptr);
    }
  } else {
    playing_ = 0;  // starts when the microphone closes
  }
  if (bar != HasSong() || !HasSong()) Layout();
  // Keep the song in view as the list plays on.
  if (const int i = ListedNow(); i >= 0) {
    const int top = static_cast<int>(SendMessageW(list_, LB_GETTOPINDEX, 0, 0)), rows = static_cast<int>(kRows);
    if (i < top || i >= top + rows) SendMessageW(list_, LB_SETTOPINDEX, i < top ? i : i - rows + 1, 0);
  }
  Changed();
}

void MusicWindow::TogglePlay() {
  if (!HasSong()) return;
  paused_ = !paused_;
  if (paused_) {
    KillTimer(hwnd_, kTimerLoad);
    player_.Pause();
  } else if (!held_ && !offline) {
    if (playing_) player_.Resume();
    else return Start(Song(current_));
  }
  Changed();
}

void MusicWindow::Next() {
  if (queue_.empty()) return;
  queueAt_ = (queueAt_ + 1) % queue_.size();
  Start(queue_[queueAt_]);
}

void MusicWindow::Hold(bool on) {
  if (held_ == on) return;
  held_ = on;
  if (!Playing() || offline) return;
  if (on) {
    KillTimer(hwnd_, kTimerLoad);
    player_.Pause();
  } else if (playing_) {
    player_.Resume();
  } else {
    Start(Song(current_));
  }
}

void MusicWindow::OnPlayer(int event, int song) {
  if (song != playing_ || !HasSong()) return;  // about an earlier song
  switch (event) {
    case Player::Started:
      KillTimer(hwnd_, kTimerLoad);
      failed_ = 0;
      if (starting_) starting_ = false, Changed();
      break;
    case Player::Ended: Next(); break;
    case Player::Failed: Skip(); break;
  }
}

void MusicWindow::Skip() {
  KillTimer(hwnd_, kTimerLoad);
  if (++failed_ < 3 && queue_.size() > 1) return Next();
  player_.Stop();
  current_ = {};
  playing_ = 0;
  failed_ = 0;
  SetStatus(L"Can\u2019t play that. Try another.", true);
  Layout();
  Changed();
}

// A song on one line: title, then artist, quieter. Its length shows when you point at it.
void MusicWindow::DrawRow(const DRAWITEMSTRUCT* d) {
  const int i = static_cast<int>(d->itemID);
  if (i < 0 || i >= static_cast<int>(songs_.size())) return;
  const Song& s = songs_[i];
  const bool now = s.id == current_.id, focus = KeyFocus(d) && GetFocus() == list_, hot = hover_ == i;
  Paint p(d->hDC, d->rcItem, surface_);
  if (!p) return;
  RECT client;
  GetClientRect(list_, &client);
  const float f = dpi_ / 96.f, in = kInset * f;
  p.Back(hot, false, focus, 6 * f);
  float right = p.w - in;
  if (now) {
    Bars(p.rt, p.b.Get(), right - 9 * f, p.h / 2, f);
    right -= 17 * f;
  } else if (hot || focus) {
    const std::wstring len = SongLength(s.seconds);
    p.Text(len, kSmall * f, kQuiet, in, right, true);
    right -= TextWidth(len, kSmall * f) + 8 * f;
  }
  const float want = std::ceil(TextWidth(s.title, kText * f)) + 1, room = right - in;
  const float artist = s.artist.empty() ? 0 : std::ceil(TextWidth(s.artist, kSmall * f)) + 8 * f;
  const float title = std::min(want, std::max(room - artist, room * 0.66f));  // a long title keeps two thirds
  p.Text(s.title, kText * f, now ? theme::Cyan : hot || focus ? theme::TextPrimary : kTitle, in, in + title);
  if (room - title > 24 * f) p.Text(s.artist, kSmall * f, kQuiet, in + title + 7 * f, right);
  if (d->rcItem.bottom > client.bottom + 1) {  // the half row at the end dissolves
    const float seen = static_cast<float>(client.bottom - d->rcItem.top);
    const D2D1_GRADIENT_STOP stops[] = {{0, Col(surface_, 0.1f)}, {0.95f, Col(surface_, 1)}};
    ComPtr<ID2D1GradientStopCollection> sc;
    ComPtr<ID2D1LinearGradientBrush> g;
    if (SUCCEEDED(p.rt->CreateGradientStopCollection(stops, 2, &sc)) &&
        SUCCEEDED(p.rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, 0}, {0, seen}), sc.Get(), &g)))
      p.rt->FillRectangle(D2D1::RectF(0, 0, p.w, p.h), g.Get());
  }
}

// Three small bars that rise and fall slowly; level when paused.
void MusicWindow::Bars(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* b, float x, float cy, float f) const {
  b->SetColor(Col(theme::Cyan, Playing() ? 1.f : 0.6f));
  const double t = Still() ? 0.9 : GetTickCount64() / 1000.0;
  for (int i = 0; i < 3; ++i) {
    const float up = Playing() && !starting_ ? static_cast<float>(0.55 + 0.45 * std::sin(t * (2.6 + i * 0.7) + i * 1.9)) : 0.12f;
    const float h = (2.f + 7.f * up) * f, l = x + i * 3.5f * f;
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(l, cy + 4.5f * f - h, l + 2 * f, cy + 4.5f * f), f, f), b);
  }
}

void MusicWindow::DrawControl(const DRAWITEMSTRUCT* d) {
  const HWND h = d->hwndItem;
  Paint p(d->hDC, d->rcItem, surface_);
  if (!p) return;
  const float f = dpi_ / 96.f, cx = p.w / 2, cy = p.h / 2;
  const bool hot = hot_ == h, pressed = d->itemState & ODS_SELECTED;
  if (h == statusLabel_) return p.Text(status_, kSmall * f, problem_ ? theme::Overdue : kQuiet, 0, p.w);
  if (h == now_) {
    wchar_t t[200] = L"";
    GetWindowTextW(now_, t, 200);
    return p.Text(t, kSmall * f, kQuiet, 0, p.w);
  }
  p.Back(hot && (h == play_ || h == next_ || h == go_), pressed, KeyFocus(d), 7 * f);
  const uint32_t ink = hot || pressed ? theme::TextPrimary : theme::TextSecondary;
  if (h == play_) {
    if (Playing()) {
      for (const float x : {cx - 3.8f * f, cx + 1.4f * f}) p.Round(x, cy - 4.5f * f, x + 2.4f * f, cy + 4.5f * f, 1.1f * f, theme::TextPrimary, 1);
    } else {
      p.Triangle(cx, cy, 9 * f, theme::TextPrimary);
    }
  } else if (h == next_) {
    p.Triangle(cx - 1.5f * f, cy, 8 * f, ink);
    p.Round(cx + 3.2f * f, cy - 4.f * f, cx + 4.8f * f, cy + 4.f * f, 0.8f * f, ink, 1);
  } else if (h == go_) {  // an arrow: off you go
    p.Ink(theme::Accent);
    p.rt->DrawLine({cx - 4 * f, cy}, {cx + 4 * f, cy}, p.b.Get(), 1.4f * f);
    p.rt->DrawLine({cx + 0.8f * f, cy - 3.3f * f}, {cx + 4.2f * f, cy}, p.b.Get(), 1.4f * f);
    p.rt->DrawLine({cx + 0.8f * f, cy + 3.3f * f}, {cx + 4.2f * f, cy}, p.b.Get(), 1.4f * f);
  } else {  // a mood: just the word, bright when it's the one on
    const wchar_t* t = SongPresets()[std::clamp(GetDlgCtrlID(h) - kIdMood, 0, 3)].name;
    p.Text(t, kText * f, asked_ == t ? theme::Cyan : ink, kInset * f, p.w);
  }
}

// Volume: a hairline. The knob appears when you reach for it.
LRESULT MusicWindow::DrawVolume(NMCUSTOMDRAW* cd) {
  if (cd->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
  RECT rc, ch{}, th{};
  GetClientRect(slider_, &rc);
  SendMessageW(slider_, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&ch));
  SendMessageW(slider_, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&th));
  Paint p(cd->hdc, rc, surface_);
  if (!p) return CDRF_DODEFAULT;
  const float f = dpi_ / 96.f, cy = p.h / 2, x = (th.left + th.right) / 2.f, l = static_cast<float>(ch.left), r = static_cast<float>(ch.right);
  const bool lit = hot_ == slider_ || GetCapture() == slider_ || GetFocus() == slider_;
  p.Round(l, cy - f, r, cy + f, f, theme::White, 0.12f);
  p.Round(l, cy - f, x, cy + f, f, lit ? theme::TextPrimary : theme::TextSecondary, 1);
  if (lit) p.rt->FillEllipse(D2D1::Ellipse({x, cy}, 4 * f, 4 * f), p.Ink(theme::TextPrimary));
  return CDRF_SKIPDEFAULT;
}

// The two hairlines: under the prompt (a soft light passes along it while songs are being found), and
// above the controls, where it fills as the song plays.
void MusicWindow::PaintSelf(HDC dc) {
  RECT rc;
  GetClientRect(hwnd_, &rc);
  Paint p(dc, rc, surface_);
  if (!p) return;
  const float f = dpi_ / 96.f, l = kPad * f, r = (kW - kPad) * f, one = std::max(1.f, std::round(f));
  const float y = static_cast<float>(Px(kPromptH));
  p.rt->FillRectangle(D2D1::RectF(l, y, r, y + one), p.Ink(theme::White, GetFocus() == edit_ ? 0.16f : 0.08f));
  if (searching_) {
    const float t = Still() ? 0.5f : static_cast<float>(GetTickCount64() % 1700) / 1700.f, w = 90 * f, x = l - w + (r - l + w) * t;
    const D2D1_GRADIENT_STOP stops[] = {{0, Col(theme::Accent, 0)}, {0.5f, Col(theme::Accent, 1)}, {1, Col(theme::Cyan, 0)}};
    ComPtr<ID2D1GradientStopCollection> sc;
    ComPtr<ID2D1LinearGradientBrush> g;
    if (SUCCEEDED(p.rt->CreateGradientStopCollection(stops, 3, &sc)) &&
        SUCCEEDED(p.rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({x, 0}, {x + w, 0}), sc.Get(), &g)))
      p.rt->FillRectangle(D2D1::RectF(std::max(l, x), y, std::min(r, x + w), y + std::max(one, 1.5f * f)), g.Get());
  }
  if (lineY_ > 0) {
    const float ly = static_cast<float>(Px(lineY_));
    p.rt->FillRectangle(D2D1::RectF(l, ly, r, ly + one), p.Ink(theme::White, 0.08f));
    const float done = current_.seconds ? std::clamp(static_cast<float>(At() / current_.seconds), 0.f, 1.f) : 0;
    p.rt->FillRectangle(D2D1::RectF(l, ly, l + (r - l) * done, ly + one), p.Ink(theme::Cyan, Playing() ? 0.85f : 0.45f));
  }
}

void MusicWindow::OnPlayTick() {
  ShowNow();
  RECT row;
  if (const int i = ListedNow(); i >= 0 && SendMessageW(list_, LB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&row)) != LB_ERR) {
    row.left = row.right - Px(24);  // only the bars
    InvalidateRect(list_, &row, FALSE);
  }
  const int px = current_.seconds ? static_cast<int>(At() / current_.seconds * Px(kW - 2 * kPad)) : 0;
  if (px != donePx_) {
    donePx_ = px;
    RECT l{0, Px(lineY_) - 1, Px(kW), Px(lineY_) + Px(2)};
    InvalidateRect(hwnd_, &l, FALSE);
  }
}

LRESULT CALLBACK MusicWindow::ChildProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
  auto* self = reinterpret_cast<MusicWindow*>(ref);
  const bool list = h == self->list_;
  auto rowAt = [&] {
    const LRESULT r = SendMessageW(h, LB_ITEMFROMPOINT, 0, lp);
    return HIWORD(r) ? -1 : static_cast<int>(LOWORD(r));
  };
  auto hover = [&](int row) {
    if (row == self->hover_) return;
    for (const int i : {self->hover_, row}) {
      RECT rc;
      if (i >= 0 && SendMessageW(h, LB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&rc)) != LB_ERR) InvalidateRect(h, &rc, FALSE);
    }
    self->hover_ = row;
  };
  if (h == self->edit_) {  // Windows' own hint is too faint here, so the hint is drawn like the rest
    const LRESULT r = DefSubclassProc(h, msg, wp, lp);
    if (msg == WM_PAINT && !GetWindowTextLengthW(h)) {
      HDC dc = GetDC(h);
      RECT rc;
      GetClientRect(h, &rc);
      if (GetFocus() == h) rc.left += 2;  // leaves the caret alone
      HideCaret(h);
      {
        Paint p(dc, rc, self->surface_);
        if (p) p.Text(L"What would you like to hear?", 12.5f * self->dpi_ / 96.f, kQuiet, 0, p.w);
      }
      ShowCaret(h);
      ReleaseDC(h, dc);
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, ChildProc, 1);
    return r;
  }
  switch (msg) {
    case WM_MOUSEMOVE: {
      if (self->hot_ != h) {
        self->hot_ = h;
        InvalidateRect(h, nullptr, FALSE);
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0};
        if (!self->offline) TrackMouseEvent(&t);
      }
      if (list) hover(rowAt());
      break;
    }
    case WM_MOUSELEAVE:
      if (self->offline) return 0;  // the self-test points without a real mouse
      if (self->hot_ == h) self->hot_ = nullptr;
      if (list) hover(-1);
      InvalidateRect(h, nullptr, FALSE);
      break;
    case WM_ERASEBKGND:
      if (h != self->list_) return 1;  // each paints every pixel it owns
      break;
    case WM_LBUTTONDOWN:
      if (h == self->slider_) {  // straight to where you clicked, then drag from there
        RECT ch{};
        SendMessageW(h, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&ch));
        const int half = static_cast<int>(SendMessageW(h, TBM_GETTHUMBLENGTH, 0, 0)) / 4, l = ch.left + half, r = ch.right - half;
        SendMessageW(h, TBM_SETPOS, TRUE, std::clamp((GET_X_LPARAM(lp) - l) * 100 / std::max(1, r - l), 0, 100));
        SendMessageW(self->hwnd_, WM_HSCROLL, TB_THUMBPOSITION, reinterpret_cast<LPARAM>(h));
      }
      break;
    case WM_LBUTTONUP:
      if (list) {
        const int row = rowAt();
        const LRESULT r = DefSubclassProc(h, msg, wp, lp);
        self->PlayAt(row);
        return r;
      }
      break;
    case WM_MOUSEWHEEL:
      if (list) {
        self->wheel_ += GET_WHEEL_DELTA_WPARAM(wp);
        const int rows = self->wheel_ / 60;  // two songs a notch
        self->wheel_ -= rows * 60;
        const int top = static_cast<int>(SendMessageW(h, LB_GETTOPINDEX, 0, 0));
        const int last = std::max(0, static_cast<int>(self->songs_.size()) - static_cast<int>(kRows));
        if (rows) SendMessageW(h, LB_SETTOPINDEX, std::clamp(top - rows, 0, last), 0);
        self->hover_ = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      }
      break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, ChildProc, 1); break;
  }
  return DefSubclassProc(h, msg, wp, lp);
}

LRESULT CALLBACK MusicWindow::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  auto* self = reinterpret_cast<MusicWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (msg == WM_NCCREATE) {
    self = static_cast<MusicWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = h;
  }
  if (msg == WM_NCDESTROY && self) {
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    self->hwnd_ = nullptr;
    self->player_.Close();  // Pebble is quitting
    self->current_ = {};
    return DefWindowProcW(h, msg, wp, lp);
  }
  return self ? self->Handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT MusicWindow::Handle(UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ACTIVATE:
      if (LOWORD(wp) == WA_INACTIVE && !offline) Hide();
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      PaintSelf(BeginPaint(hwnd_, &ps));
      EndPaint(hwnd_, &ps);
      return 0;
    }
    case WM_CTLCOLORLISTBOX:
      return reinterpret_cast<LRESULT>(bg_);
    case WM_CTLCOLOREDIT: {
      HDC dc = reinterpret_cast<HDC>(wp);
      SetTextColor(dc, Rgb(theme::TextPrimary));
      SetBkColor(dc, Rgb(surface_));
      return reinterpret_cast<LRESULT>(bg_);
    }
    case WM_DRAWITEM: {
      const auto* d = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
      d->hwndItem == list_ ? DrawRow(d) : DrawControl(d);
      return TRUE;
    }
    case WM_NOTIFY: {
      auto* nm = reinterpret_cast<NMHDR*>(lp);
      if (nm->hwndFrom == slider_ && nm->code == NM_CUSTOMDRAW) return DrawVolume(reinterpret_cast<NMCUSTOMDRAW*>(lp));
      break;
    }
    case WM_HSCROLL:
      if (reinterpret_cast<HWND>(lp) == slider_) {
        volume = static_cast<int>(SendMessageW(slider_, TBM_GETPOS, 0, 0));
        player_.SetVolume(volume / 100.0);
        InvalidateRect(slider_, nullptr, FALSE);
        if (LOWORD(wp) != TB_THUMBTRACK && onVolume) onVolume(volume);
        return 0;
      }
      break;
    case WM_COMMAND:
      if (reinterpret_cast<HWND>(lp) == edit_ && (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
      }
      if (reinterpret_cast<HWND>(lp) == edit_ && HIWORD(wp) == EN_CHANGE) {
        ShowWindow(go_, CanGo() ? SW_SHOWNA : SW_HIDE);
        if (GetWindowTextLengthW(edit_) < 2) InvalidateRect(edit_, nullptr, TRUE);  // the hint comes or goes
        return 0;
      }
      if (LOWORD(wp) >= kIdMood && LOWORD(wp) < kIdMood + 4) {
        const wchar_t* name = SongPresets()[LOWORD(wp) - kIdMood].name;
        SetWindowTextW(edit_, name);
        Search(name);
        return 0;
      }
      switch (LOWORD(wp)) {
        case IDOK: {  // Enter: whatever has the focus
          const HWND f = GetFocus();
          if (f == list_) {
            PlayAt(static_cast<int>(SendMessageW(list_, LB_GETCURSEL, 0, 0)));
          } else if (f && f != edit_ && f != slider_ && IsChild(hwnd_, f)) {
            SendMessageW(f, BM_CLICK, 0, 0);
          } else {
            Search(Prompt());
          }
          return 0;
        }
        case IDCANCEL: Hide(true); return 0;
        case kIdGo:
          if (!offline) SetFocus(edit_);  // the arrow is about to go
          Search(Prompt());
          return 0;
        case kIdPlay: TogglePlay(); return 0;
        case kIdNext: Next(); return 0;
      }
      break;
    case WM_TIMER:
      if (wp == kTimerLoad) Skip();
      if (wp == kTimerMove) OnMove();
      if (wp == kTimerPlay) OnPlayTick();
      return 0;
    case WM_APP_SONGS: {
      std::unique_ptr<SongResult> r(reinterpret_cast<SongResult*>(lp));
      if (r->id == searchId_) ShowSongs(*r);
      return 0;
    }
    case WM_APP_PLAYER:
      OnPlayer(static_cast<int>(wp), static_cast<int>(lp));
      return 0;
    case WM_CLOSE:
      Hide(true);
      return 0;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace pebble
