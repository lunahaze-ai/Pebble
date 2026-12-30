#include "Settings.h"

#include "DarkUi.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <thread>
#include <vector>

#include "../ui/Theme.h"
#include "Version.h"
#include "../voice/Audio.h"
#include "../voice/Deepgram.h"

// Common Controls 6 so the dark control themes apply.
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace pebble {

namespace {

constexpr UINT WM_APP_CHECKED = WM_APP + 1;
constexpr UINT WM_APP_AI = WM_APP + 2;        // wp: generation, lp: EngineStatus[2] (receiver deletes)
constexpr UINT WM_APP_SIGNED_IN = WM_APP + 3; // the sign-in window closed
constexpr int kIdRemove = 101, kIdLink = 102, kIdSlider = 103, kIdSwitch = 104, kIdStartupLabel = 105, kIdAmbSwitch = 106,
              kIdAmbLabel = 107, kIdUpdSwitch = 108, kIdUpdLabel = 109, kIdTab = 110 /*110..112*/, kIdAiCheck = 120, kIdAiSignIn = 121, kIdAiLink = 122, kIdUpdButton = 123;
constexpr int kNotChecked = 99;
constexpr float kW = 384, kPad = 16;  // as tall as the page needs
constexpr float kHeader = 40, kTop = 84;  // pages start below the tabs
constexpr wchar_t kClass[] = L"PebbleSettings";
constexpr wchar_t kConsoleUrl[] = L"https://console.deepgram.com/";
constexpr wchar_t kClaudeSetupUrl[] = L"https://code.claude.com/docs/en/setup";
constexpr const wchar_t* kTabNames[] = {L"General", L"Voice", L"AI sorting"};

COLORREF Rgb(uint32_t c) { return RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

}  // namespace

SettingsWindow::~SettingsWindow() {
  Close();
  if (body_) DeleteObject(body_);
  if (small_) DeleteObject(small_);
  if (strong_) DeleteObject(strong_);
  if (bg_) DeleteObject(bg_);
  if (field_) DeleteObject(field_);
  if (group_) DeleteObject(group_);
}

int SettingsWindow::Px(float dip) const { return static_cast<int>(std::lround(dip * dpi_ / 96.f)); }

void SettingsWindow::Show(HWND owner, HICON icon, int page) {
  icon_ = icon;
  if (!hwnd_) Create(owner);
  if (!hwnd_) return;
  Refresh();
  ShowPage(page < 0 ? page_ : page);
  ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(hwnd_);
  SetFocus(page_ == kVoice ? edit_ : tabs_[page_]);
}

void SettingsWindow::ShowPage(int page) {
  page_ = std::clamp(page, 0, 2);
  if (!hwnd_) return;
  for (int i = 0; i < 3; ++i)
    for (HWND h : pages_[i]) ShowWindow(h, i == page_ ? SW_SHOWNA : SW_HIDE);
  for (HWND t : tabs_) InvalidateRect(t, nullptr, TRUE);
  if (page_ != kAi) ShowAi();  // hides the AI page's optional controls
  Refresh();
  if (!checking_) SetResult(L"", Rgb(theme::TextSecondary));  // a message belongs to the page it came from
  page_ == kAi ? ShowAi() : Layout();
  InvalidateRect(hwnd_, nullptr, TRUE);
  if (page_ == kAi && !aiChecked_ && !aiChecking_) CheckAi();
}

// Asks both CLIs for their status on a worker thread (each takes a second or two).
void SettingsWindow::CheckAi() {
  aiChecking_ = true;
  const int gen = ++aiGen_;
  ShowAi();
  HWND target = hwnd_;
  std::thread([target, gen] {
    auto* r = new EngineStatus[2]{CheckEngine(Engine::Claude), CheckEngine(Engine::Codex)};
    if (!PostMessageW(target, WM_APP_AI, gen, reinterpret_cast<LPARAM>(r))) delete[] r;
  }).detach();
}

std::wstring SettingsWindow::AiText() const {
  wchar_t a[256], b[256];
  GetWindowTextW(aiStatus_, a, 256);
  GetWindowTextW(aiDetail_, b, 256);
  return std::wstring(a) + L" | " + b;
}

void SettingsWindow::Pretend(const EngineStatus& claude) {
  ++aiGen_;
  claude_ = claude;
  aiChecked_ = true;
  aiChecking_ = false;
  ShowAi();
  InvalidateRect(hwnd_, nullptr, TRUE);
}

void SettingsWindow::ShowAi() {
  if (!hwnd_) return;
  std::wstring status, detail, codex;
  bool canSignIn = false;
  if (aiChecking_ && !aiChecked_) {
    status = L"Checking Claude Code\u2026";
  } else if (!claude_.installed) {
    status = L"Claude Code isn\u2019t installed";
    detail = L"Install the Claude app or Claude Code, then choose Check again. Until then, notes go to Inbox as written.";
  } else if (!claude_.signInKnown) {
    status = L"Claude Code didn\u2019t answer";
    detail = L"Pebble couldn\u2019t ask whether you\u2019re signed in. Try Check again.";
    canSignIn = true;
  } else if (!claude_.signedIn) {
    status = L"Claude Code needs you to sign in";
    detail = L"Sign in opens Claude\u2019s own sign-in in a window. Pebble never sees your details.";
    canSignIn = true;
  } else {
    status = L"Ready \u00b7 Claude Code " + claude_.version.substr(0, claude_.version.find(L' '));
    detail = L"Signed in";
    if (IsClaudeAppCopy(claude_.exe)) detail += L" \u00b7 from the Claude app";
    if (!claude_.plan.empty()) detail += L" \u00b7 " + claude_.plan + L" plan";
    if (claude_.daysLeft >= 0 && claude_.daysLeft <= 7)
      detail += L" \u00b7 sign-in renews in " + std::to_wstring(claude_.daysLeft) + (claude_.daysLeft == 1 ? L" day" : L" days");
    canSignIn = claude_.daysLeft >= 0 && claude_.daysLeft <= 3;
  }
  if (signingIn_) detail = L"Finish signing in in the window that opened. Pebble checks again when it closes.";
  if (!aiChecked_) codex = L"Checking\u2026";
  else if (!codex_.installed) codex = L"Not installed on this PC. Pebble sorts with Claude Code.";
  else
    codex = L"Installed" + (codex_.version.empty() ? L"" : L" (" + codex_.version + L")") +
            (codex_.signInKnown ? (codex_.signedIn ? L", signed in." : L", not signed in.") : L".") +
            L" Pebble sorts with Claude Code; Codex isn\u2019t wired in yet.";
  SetWindowTextW(aiStatus_, status.c_str());
  SetWindowTextW(aiDetail_, detail.c_str());
  SetWindowTextW(codexStatus_, codex.c_str());
  EnableWindow(aiCheck_, !aiChecking_ && !signingIn_);
  EnableWindow(aiSignIn_, canSignIn && !signingIn_);
  ShowWindow(aiSignIn_, page_ == kAi && (canSignIn || signingIn_) ? SW_SHOWNA : SW_HIDE);
  ShowWindow(aiLink_, page_ == kAi && aiChecked_ && !claude_.installed ? SW_SHOWNA : SW_HIDE);
  if (page_ == kAi) Layout();  // the words decide the height
}

void SettingsWindow::SignIn() {
  HANDLE proc = StartSignIn(Engine::Claude);
  if (!proc) {
    SetResult(L"Couldn\u2019t open Claude Code\u2019s sign-in.", Rgb(theme::Overdue));
    return;
  }
  signingIn_ = true;
  ShowAi();
  HWND target = hwnd_;
  std::thread([target, proc] {
    WaitForSingleObject(proc, INFINITE);
    CloseHandle(proc);
    PostMessageW(target, WM_APP_SIGNED_IN, 0, 0);
  }).detach();
}

void SettingsWindow::Close() {
  ++generation_;  // a check still in flight is ignored
  checking_ = false;
  Wipe(pendingKey_);
  if (hwnd_) DestroyWindow(hwnd_);
}

void SettingsWindow::Create(HWND owner) {
  owner_ = owner;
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
  if (!bg_) bg_ = CreateSolidBrush(Rgb(theme::base::Surface));
  if (!group_) group_ = CreateSolidBrush(Rgb(darkui::GroupFill));
  if (!field_) field_ = CreateSolidBrush(Rgb(theme::base::Field));

  HMONITOR mon = MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(mon, &mi);
  dpi_ = owner ? GetDpiForWindow(owner) : 96;
  const DWORD style = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
  const DWORD ex = WS_EX_APPWINDOW | WS_EX_CONTROLPARENT;
  const int w = Px(kW), h = Px(360);  // about the tallest page; Layout fits each one, the top stays put
  const RECT& wa = mi.rcWork;
  const int x = wa.left + (wa.right - wa.left - w) / 2, y = wa.top + (wa.bottom - wa.top - h) / 2;
  hwnd_ = CreateWindowExW(ex, kClass, L"Pebble settings", style, x, y, w, h, owner, nullptr, inst, this);
  if (!hwnd_) return;

  darkui::StyleFrame(hwnd_);
  if (HICON icon = icon_) {
    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
    SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
  }

  auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD st, int id, DWORD exStyle = 0) {
    return CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | st, 0, 0, 10, 10, hwnd_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
  };
  heading_ = make(L"STATIC", L"Settings", SS_LEFT, 0);
  opacityLabel_ = make(L"STATIC", L"Opacity when idle", SS_LEFT, 0);
  opacityValue_ = make(L"STATIC", L"", SS_RIGHT, 0);
  slider_ = make(TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS | TBS_BOTH, kIdSlider);
  SendMessageW(slider_, TBM_SETRANGE, FALSE, MAKELPARAM(40, 100));
  SendMessageW(slider_, TBM_SETLINESIZE, 0, 5);
  SendMessageW(slider_, TBM_SETPAGESIZE, 0, 10);
  opacityNote_ = make(L"STATIC", L"", SS_LEFT, 0);
  startupLabel_ = make(L"STATIC", L"Start with Windows", SS_LEFT | SS_NOTIFY, kIdStartupLabel);
  ambLabel_ = make(L"STATIC", L"Match my background", SS_LEFT | SS_NOTIFY, kIdAmbLabel);
  ambNote_ = make(L"STATIC", L"Takes on the colours around it", SS_LEFT, 0);
  ambSwitch_ = make(L"BUTTON", L"Match my background", WS_TABSTOP | BS_OWNERDRAW, kIdAmbSwitch);
  switch_ = make(L"BUTTON", L"Start with Windows", WS_TABSTOP | BS_OWNERDRAW, kIdSwitch);
  updLabel_ = make(L"STATIC", L"Update automatically", SS_LEFT | SS_NOTIFY, kIdUpdLabel);
  updNote_ = make(L"STATIC", L"Installs while you\u2019re away from Pebble", SS_LEFT, 0);
  updSwitch_ = make(L"BUTTON", L"Update automatically", WS_TABSTOP | BS_OWNERDRAW, kIdUpdSwitch);
  updStatus_ = make(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 0);
  updButton_ = make(L"BUTTON", L"Check for updates", WS_TABSTOP | BS_OWNERDRAW, kIdUpdButton);
  for (int i = 0; i < 3; ++i) tabs_[i] = make(L"BUTTON", kTabNames[i], WS_TABSTOP | BS_OWNERDRAW, kIdTab + i);
  aiDesc_ = make(L"STATIC",
                 L"When a note holds several tasks, your own Claude Code splits and files them. It uses your "
                 L"Claude sign-in, which Pebble never sees.",
                 SS_LEFT, 0);
  aiStatus_ = make(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 0);
  aiDetail_ = make(L"STATIC", L"", SS_LEFT, 0);
  aiCheck_ = make(L"BUTTON", L"Check again", WS_TABSTOP | BS_OWNERDRAW, kIdAiCheck);
  aiSignIn_ = make(L"BUTTON", L"Sign in\u2026", WS_TABSTOP | BS_OWNERDRAW, kIdAiSignIn);
  aiLink_ = make(L"STATIC", L"Install Claude Code \u2197", SS_RIGHT | SS_NOTIFY, kIdAiLink);
  codexTitle_ = make(L"STATIC", L"Codex", SS_LEFT, 0);
  codexStatus_ = make(L"STATIC", L"", SS_LEFT, 0);
  desc_ = make(L"STATIC",
               L"Recordings go to Deepgram to become text. Your key stays in Windows Credential Manager and is never "
               L"shown again.",
               SS_LEFT, 0);
  statusLabel_ = make(L"STATIC", L"", SS_LEFT, 0);
  link_ = make(L"STATIC", L"Get a key \u2197", SS_RIGHT | SS_NOTIFY, kIdLink);
  edit_ = make(L"EDIT", L"", WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 0);
  resultLabel_ = make(L"STATIC", L"", SS_LEFT, 0);
  remove_ = make(L"BUTTON", L"Remove", WS_TABSTOP | BS_OWNERDRAW, kIdRemove);
  close_ = make(L"BUTTON", L"Close", WS_TABSTOP | BS_OWNERDRAW, IDCANCEL);
  save_ = make(L"BUTTON", L"Save", WS_TABSTOP | BS_OWNERDRAW, IDOK);  // drawn as the accent primary button
  darkui::SetHint(edit_, L"Paste your Deepgram API key");
  SendMessageW(edit_, EM_LIMITTEXT, 200, 0);
  SetWindowTheme(edit_, L"DarkMode_CFD", nullptr);
  // Refresh shows link_ or remove_ on the Voice page, ShowAi the sign-in button and link on the AI one.
  pages_[kGeneral] = {opacityLabel_, opacityValue_, slider_, opacityNote_, ambLabel_, ambSwitch_, ambNote_,
                      startupLabel_, switch_, updLabel_, updSwitch_, updNote_, updStatus_, updButton_};
  pages_[kVoice] = {desc_, statusLabel_, edit_, save_};
  pages_[kAi] = {aiDesc_, aiStatus_, aiDetail_, aiCheck_, codexTitle_, codexStatus_};
  for (HWND b : {tabs_[0], tabs_[1], tabs_[2], ambSwitch_, switch_, updSwitch_, updButton_, aiCheck_, aiSignIn_, remove_,
                 close_, save_})
    darkui::TrackHover(b);
  ShowWindow(aiSignIn_, SW_HIDE);  // shown by ShowAi only when there is something to sign in to
  ShowWindow(aiLink_, SW_HIDE);
  MakeFonts();
  Layout();
}

void SettingsWindow::MakeFonts() {
  for (HFONT* f : {&body_, &strong_, &small_})
    if (*f) DeleteObject(*f), *f = nullptr;
  auto font = [&](float px, int weight, const wchar_t* face) {
    return CreateFontW(-Px(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
  };
  body_ = font(12.5f, FW_NORMAL, L"Segoe UI Variable Text");
  strong_ = font(12.5f, FW_SEMIBOLD, L"Segoe UI Variable Text");
  small_ = font(11.5f, FW_NORMAL, L"Segoe UI Variable Text");
  auto set = [](HWND h, HFONT f) { SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE); };
  for (HWND h : {heading_, aiStatus_}) set(h, strong_);
  for (HWND h : {opacityNote_, ambNote_, updNote_, updStatus_, desc_, resultLabel_, aiDesc_, aiDetail_, codexStatus_}) set(h, small_);
  for (HWND h : {opacityLabel_, opacityValue_, startupLabel_, ambLabel_, updLabel_, statusLabel_, link_, edit_, aiLink_,
                 codexTitle_, updButton_, aiCheck_, aiSignIn_, remove_, close_, save_})
    set(h, body_);
}

// Groups of rows: what it is on the left, its control on the right. The window ends where the page does.
void SettingsWindow::Layout() {
  if (!hwnd_) return;
  auto place = [&](HWND h, float x, float y, float w, float hh) {
    SetWindowPos(h, nullptr, Px(x), Px(y), Px(w), Px(hh), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
  };
  // How tall a text is when wrapped to a width, in DIPs.
  auto tall = [&](HWND h, float w) {
    wchar_t text[512] = L"";
    GetWindowTextW(h, text, 512);
    if (!text[0]) return 0.f;
    HDC dc = GetDC(hwnd_);
    HGDIOBJ of = SelectObject(dc, small_);
    RECT r{0, 0, Px(w), 0};
    DrawTextW(dc, text, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, of);
    ReleaseDC(hwnd_, dc);
    return std::ceil(r.bottom * 96.f / dpi_) + 1;
  };
  groups_.clear();
  lines_.clear();
  dot_ = {};
  const float inner = kW - 2 * kPad, l = kPad + 12, r = kW - kPad - 12, rowW = r - l;
  auto group = [&](float top, float bottom) { groups_.push_back({Px(kPad), Px(top), Px(kW - kPad), Px(bottom)}); };
  auto line = [&](float y) { lines_.push_back({Px(l), Px(y), Px(r), Px(y) + 1}); };

  place(heading_, kPad, 13, 200, 18);
  place(close_, kW - 8 - 26, 8, 26, 26);
  track_ = {Px(kPad), Px(kHeader + 2), Px(kW - kPad), Px(kHeader + 32)};
  const float tabW = (inner - 4) / 3;
  for (int i = 0; i < 3; ++i) place(tabs_[i], kPad + 2 + i * tabW, kHeader + 4, tabW, 26);

  float y = kTop;
  if (page_ == kGeneral) {
    constexpr float kRow = 48, kLow = 40, kSw = 36, kSwH = 20;
    place(opacityLabel_, l, y + 7, 160, 18);
    place(opacityNote_, l, y + 25, rowW - 148, 16);
    place(slider_, r - 144, y + 13, 108, 22);
    place(opacityValue_, r - 38, y + 15, 38, 18);
    line(y + kRow);
    place(ambLabel_, l, y + kRow + 7, rowW - 50, 18);
    place(ambNote_, l, y + kRow + 25, rowW - 50, 16);
    place(ambSwitch_, r - kSw, y + kRow + 14, kSw, kSwH);
    group(y, y + 2 * kRow);
    y += 2 * kRow + 10;
    place(startupLabel_, l, y + 11, rowW - 50, 18);
    place(switch_, r - kSw, y + 10, kSw, kSwH);
    group(y, y + kLow);
    y += kLow + 10;
    place(updLabel_, l, y + 7, rowW - 50, 18);
    place(updNote_, l, y + 25, rowW - 50, 16);
    place(updSwitch_, r - kSw, y + 14, kSw, kSwH);
    line(y + kRow);
    place(updStatus_, l, y + kRow + 13, rowW - 134, 16);
    place(updButton_, r - 126, y + kRow + 7, 126, 28);
    group(y, y + kRow + 42);
    y += kRow + 42;
  } else if (page_ == kVoice) {
    place(statusLabel_, l, y + 11, rowW - 90, 18);
    place(link_, r - 90, y + 11, 90, 18);
    place(remove_, r - 62, y + 6, 68, 28);  // its words, not its edge, line up with the rows
    const RECT in = darkui::FieldInset(RECT{Px(l), Px(y + 40), Px(r - 80), Px(y + 70)}, dpi_);
    SetWindowPos(edit_, nullptr, in.left, in.top, in.right - in.left, in.bottom - in.top, SWP_NOZORDER | SWP_NOACTIVATE);
    place(save_, r - 72, y + 40, 72, 30);
    group(y, y + 82);
    y += 92;
    const float h = tall(desc_, inner - 4);
    place(desc_, kPad + 2, y, inner - 4, h);
    y += h;
  } else {
    const bool sign = IsWindowVisible(aiSignIn_), get = IsWindowVisible(aiLink_), below = sign || get;
    const float textW = rowW - 16 - (below ? 0 : 104), h = tall(aiDetail_, textW);
    place(aiStatus_, l + 16, y + 9, textW, 18);
    place(aiDetail_, l + 16, y + 27, textW, h);
    dot_ = {Px(l), Px(y + 14.5f), Px(l) + Px(8), Px(y + 14.5f) + Px(8)};
    float end = y + 27 + h + 10;
    if (below) {
      place(aiSignIn_, l + 16, end - 2, 84, 28);
      place(aiCheck_, sign ? l + 108 : l + 16, end - 2, 96, 28);
      place(aiLink_, r - 130, end + 3, 130, 18);
      end += 36;
    } else {
      end = std::max(end, y + 48);
      place(aiCheck_, r - 96, (y + end) / 2 - 14, 96, 28);
    }
    line(end);
    const float ch = tall(codexStatus_, rowW - 16);
    place(codexTitle_, l + 16, end + 9, rowW - 16, 18);
    place(codexStatus_, l + 16, end + 27, rowW - 16, ch);
    group(y, end + 27 + ch + 10);
    y = end + 27 + ch + 20;
    const float dh = tall(aiDesc_, inner - 4);
    place(aiDesc_, kPad + 2, y, inner - 4, dh);
    y += dh;
  }
  // What just happened, only when there is something to say.
  if (const float h = tall(resultLabel_, inner - 4)) {
    place(resultLabel_, kPad + 2, y + 10, inner - 4, h);
    y += 10 + h;
  } else {
    place(resultLabel_, kPad + 2, 0, 0, 0);
  }
  y += kPad;
  // The top edge stays where it is, unless the page would run off the bottom of the screen.
  RECT wr{};
  GetWindowRect(hwnd_, &wr);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
  const int top = std::max<int>(mi.rcWork.top, std::min<int>(wr.top, mi.rcWork.bottom - Px(y)));
  SetWindowPos(hwnd_, nullptr, wr.left, top, Px(kW), Px(y), SWP_NOZORDER | SWP_NOACTIVATE);
}

bool SettingsWindow::Plain(HWND c) const { return c == heading_ || c == desc_ || c == aiDesc_ || c == resultLabel_; }

void SettingsWindow::SetOpacityText() {
  const int pos = static_cast<int>(SendMessageW(slider_, TBM_GETPOS, 0, 0));
  SetWindowTextW(opacityValue_, opacityLocked ? L"100%" : (std::to_wstring(pos) + L"%").c_str());
  SetWindowTextW(opacityNote_, opacityLocked
                                   ? L"Windows has transparency off"
                                   : L"Solid when you point at it");
}

void SettingsWindow::ToggleStartup() {
  const bool want = !startup;
  startup = onStartup ? onStartup(want) : want;
  InvalidateRect(switch_, nullptr, TRUE);
  if (startup != want) SetResult(L"Windows didn\u2019t accept the startup change.", Rgb(theme::Overdue));
}

void SettingsWindow::SetUpdate(Update state, const std::wstring& version) {
  update_ = state;
  updateVersion_ = version;
  if (!hwnd_) return;
  const wchar_t* text = L"Version " PEBBLE_VERSION;
  std::wstring ready;
  switch (state) {
    case Update::Idle: break;
    case Update::Checking: text = L"Looking for a new version\u2026"; break;
    case Update::Latest: text = L"\u2713  " PEBBLE_VERSION L" is the newest version"; break;
    case Update::Ready:
      ready = L"Pebble " + version + L" is ready";
      text = ready.c_str();
      break;
    case Update::Offline: text = L"Couldn\u2019t reach GitHub. Try again."; break;
    case Update::Failed: text = L"Couldn\u2019t get the update. Try later."; break;
    case Update::Busy: text = L"Finish the task you\u2019re adding first"; break;
    case Update::Preview: text = L"The preview doesn\u2019t update"; break;
  }
  SetWindowTextW(updStatus_, text);
  const bool restart = state == Update::Ready || state == Update::Busy;
  SetWindowTextW(updButton_, restart ? L"Restart to update" : L"Check for updates");
  EnableWindow(updButton_, state != Update::Checking);
  InvalidateRect(updStatus_, nullptr, TRUE);
  InvalidateRect(updButton_, nullptr, TRUE);
}

void SettingsWindow::Refresh() {
  SetUpdate(update_, updateVersion_);
  SendMessageW(slider_, TBM_SETPOS, TRUE, opacityLocked ? 100 : opacity);
  EnableWindow(slider_, !opacityLocked);
  SetOpacityText();
  InvalidateRect(slider_, nullptr, TRUE);
  InvalidateRect(switch_, nullptr, TRUE);
  InvalidateRect(ambSwitch_, nullptr, TRUE);
  InvalidateRect(updSwitch_, nullptr, TRUE);
  const bool has = HasDeepgramKey();
  status_ = has ? L"\u25CF  Key saved" : L"No key saved yet";
  statusColor_ = Rgb(has ? theme::Success : theme::TextTertiary);
  SetWindowTextW(statusLabel_, status_.c_str());
  EnableWindow(remove_, has);
  // One place for the one that helps: get a key, or remove the saved one.
  ShowWindow(link_, page_ == kVoice && !has ? SW_SHOWNA : SW_HIDE);
  ShowWindow(remove_, page_ == kVoice && has ? SW_SHOWNA : SW_HIDE);
  SetWindowTextW(save_, has ? L"Replace" : L"Save");
}

void SettingsWindow::SetResult(const std::wstring& text, COLORREF color) {
  result_ = text;
  resultColor_ = color;
  if (!hwnd_) return;
  SetWindowTextW(resultLabel_, text.c_str());
  Layout();
  InvalidateRect(resultLabel_, nullptr, TRUE);
}

void SettingsWindow::Save() {
  if (checking_) return;
  const int len = GetWindowTextLengthW(edit_);
  std::wstring raw(static_cast<size_t>(len) + 1, L'\0');
  GetWindowTextW(edit_, raw.data(), len + 1);
  raw.resize(len);
  std::wstring key = CleanKey(raw);
  Wipe(raw);
  if (key.empty()) {
    SetResult(L"Paste your key first.", Rgb(theme::Overdue));
    SetFocus(edit_);
    return;
  }
  if (key.size() < 16 || key.find_first_of(L" \t\r\n") != std::wstring::npos) {
    Wipe(key);
    SetResult(L"That doesn\u2019t look like a Deepgram API key.", Rgb(theme::Overdue));
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    SetFocus(edit_);
    return;
  }
  pendingKey_ = std::move(key);
  const int gen = ++generation_;
  if (skipCheck) return OnChecked(kNotChecked, gen);
  checking_ = true;
  EnableWindow(save_, FALSE);
  SetResult(L"Checking the key with Deepgram\u2026", Rgb(theme::TextSecondary));
  HWND h = hwnd_;
  std::thread([h, gen, copy = pendingKey_]() mutable {
    int status = 0;
    const int r = static_cast<int>(CheckDeepgramKey(std::move(copy), &status));
    PostMessageW(h, WM_APP_CHECKED, static_cast<WPARAM>(r | (status << 8)), gen);
  }).detach();
}

void SettingsWindow::OnChecked(int check, int generation, int status) {
  if (generation != generation_) return;
  checking_ = false;
  EnableWindow(save_, TRUE);
  if (check == static_cast<int>(KeyCheck::Rejected)) {
    Wipe(pendingKey_);
    SetResult(L"Deepgram rejected this key (HTTP " + std::to_wstring(status) + L"), so it wasn\u2019t saved.",
              Rgb(theme::Overdue));
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    SetFocus(edit_);
    return;
  }
  const bool stored = WriteDeepgramKey(pendingKey_);
  Wipe(pendingKey_);
  if (!stored) {
    SetResult(L"Windows couldn\u2019t store the key.", Rgb(theme::Overdue));
    return;
  }
  SetWindowTextW(edit_, L"");
  if (check == static_cast<int>(KeyCheck::Works))
    SetResult(L"Saved. Deepgram accepted the key.", Rgb(theme::Success));
  else if (check == static_cast<int>(KeyCheck::Unreachable))
    SetResult(status ? L"Saved, but Deepgram couldn\u2019t confirm it (HTTP " + std::to_wstring(status) + L")."
                     : L"Saved, but Deepgram couldn\u2019t be reached to check it.",
              Rgb(theme::TextSecondary));
  else
    SetResult(L"Saved.", Rgb(theme::Success));
  Refresh();
}

void SettingsWindow::Remove() {
  DeleteDeepgramKey();
  Refresh();
  SetResult(HasDeepgramKey() ? L"Windows couldn\u2019t remove the key." : L"Key removed from this PC.",
            Rgb(theme::TextSecondary));
}

LRESULT CALLBACK SettingsWindow::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* self = static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = h;
  }
  auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (msg == WM_NCDESTROY) {
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    if (self) self->hwnd_ = nullptr;
    return DefWindowProcW(h, msg, wp, lp);
  }
  return self && self->hwnd_ == h ? self->Handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT SettingsWindow::Handle(UINT msg, WPARAM wp, LPARAM lp) {
  if (LRESULT out = 0; darkui::HandleFrame(hwnd_, msg, wp, lp, Px(kHeader), out)) return out;
  switch (msg) {
    case WM_ERASEBKGND: {
      RECT rc;
      GetClientRect(hwnd_, &rc);
      HDC dc = reinterpret_cast<HDC>(wp);
      FillRect(dc, &rc, bg_);
      std::vector<darkui::Panel> panels = {{track_, theme::base::Field, darkui::GroupEdge, 8}};
      for (const RECT& g : groups_) panels.push_back({g, darkui::GroupFill, darkui::GroupEdge, 9});
      if (page_ == kAi) {  // status dot: green ready, warm when something needs doing, grey while checking
        const uint32_t c = !aiChecked_ ? theme::TextTertiary : aiReady() ? theme::Success : theme::Overdue;
        panels.push_back({dot_, c, c, 4});
      }
      darkui::PaintPanels(hwnd_, dc, panels, lines_, dpi_);
      if (page_ == kVoice) darkui::PaintFields(hwnd_, dc, {edit_}, dpi_);
      return 1;
    }
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(wp);
      const HWND c = reinterpret_cast<HWND>(lp);
      COLORREF text = Rgb(theme::TextSecondary);
      if (c == heading_ || c == opacityLabel_ || c == startupLabel_ || c == ambLabel_ || c == updLabel_ || c == aiStatus_ ||
          c == codexTitle_)
        text = Rgb(theme::TextPrimary);
      else if (c == statusLabel_) text = statusColor_;
      else if (c == updStatus_)
        text = Rgb(update_ == Update::Latest ? theme::Success : update_ == Update::Ready ? theme::TextPrimary
                   : update_ == Update::Offline || update_ == Update::Failed ? theme::Overdue : theme::TextSecondary);
      else if (c == link_ || c == aiLink_) text = Rgb(theme::Accent);
      else if (c == resultLabel_) text = resultColor_;
      SetTextColor(dc, text);
      SetBkColor(dc, Rgb(Plain(c) ? theme::base::Surface : darkui::GroupFill));
      return reinterpret_cast<LRESULT>(Plain(c) ? bg_ : group_);
    }
    case WM_CTLCOLOREDIT: {
      HDC dc = reinterpret_cast<HDC>(wp);
      SetTextColor(dc, Rgb(theme::TextPrimary));
      SetBkColor(dc, Rgb(theme::base::Field));
      return reinterpret_cast<LRESULT>(field_);
    }
    case WM_DRAWITEM: {
      const auto* d = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
      constexpr uint32_t kIn = darkui::GroupFill;
      for (int i = 0; i < 3; ++i)
        if (d->hwndItem == tabs_[i]) return darkui::DrawSegment(d, {.on = i == page_}, body_, strong_, dpi_), TRUE;
      if (d->hwndItem == close_) return darkui::DrawClose(d, theme::base::Surface, dpi_), TRUE;
      if (d->hwndItem == updSwitch_) return darkui::DrawSwitch(d, autoUpdate, kIn, dpi_), TRUE;
      if (d->hwndItem == ambSwitch_) return darkui::DrawSwitch(d, ambient, kIn, dpi_), TRUE;
      if (d->hwndItem == switch_) return darkui::DrawSwitch(d, startup, kIn, dpi_), TRUE;
      using darkui::Button;
      if (d->hwndItem == save_) return darkui::DrawButton(d, Button::Primary, strong_, kIn, dpi_), TRUE;
      if (d->hwndItem == aiSignIn_) return darkui::DrawButton(d, Button::Primary, strong_, kIn, dpi_), TRUE;
      if (d->hwndItem == remove_) return darkui::DrawButton(d, Button::Danger, body_, kIn, dpi_), TRUE;
      if (d->hwndItem == updButton_) {
        const bool restart = update_ == Update::Ready || update_ == Update::Busy;  // now it's the thing to do
        return darkui::DrawButton(d, restart ? Button::Primary : Button::Secondary, restart ? strong_ : body_,
                                  kIn, dpi_), TRUE;
      }
      if (d->hwndItem == aiCheck_)
        return darkui::DrawButton(d, Button::Secondary, body_, kIn, dpi_), TRUE;
      break;
    }
    case WM_NOTIFY: {
      auto* nm = reinterpret_cast<NMHDR*>(lp);
      if (nm->hwndFrom == slider_ && nm->code == NM_CUSTOMDRAW) return darkui::DrawSlider(reinterpret_cast<NMCUSTOMDRAW*>(lp), darkui::GroupFill, dpi_);
      break;
    }
    case WM_HSCROLL:
      if (reinterpret_cast<HWND>(lp) == slider_) {
        const int code = LOWORD(wp);
        opacity = static_cast<int>(SendMessageW(slider_, TBM_GETPOS, 0, 0));
        SetOpacityText();
        InvalidateRect(slider_, nullptr, FALSE);
        if (code != TB_ENDTRACK && onOpacity) onOpacity(opacity, code != TB_THUMBTRACK);
        if (code == TB_ENDTRACK && onOpacity) onOpacity(opacity, true);
        return 0;
      }
      break;
    case WM_SETCURSOR:
      if (reinterpret_cast<HWND>(wp) == switch_ || reinterpret_cast<HWND>(wp) == startupLabel_ ||
          reinterpret_cast<HWND>(wp) == ambSwitch_ || reinterpret_cast<HWND>(wp) == ambLabel_ ||
          reinterpret_cast<HWND>(wp) == updSwitch_ || reinterpret_cast<HWND>(wp) == updLabel_) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
      }
      if (reinterpret_cast<HWND>(wp) == link_ || reinterpret_cast<HWND>(wp) == aiLink_) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
      }
      break;
    case WM_COMMAND:
      if (reinterpret_cast<HWND>(lp) == edit_ && (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)) {
        RECT fr = darkui::FieldFrame(edit_, dpi_);
        InflateRect(&fr, 2, 2);
        InvalidateRect(hwnd_, &fr, TRUE);  // the frame lights up while typing
      }
      switch (LOWORD(wp)) {
        case IDOK: Save(); return 0;
        case IDCANCEL: Close(); return 0;
        case kIdRemove: Remove(); return 0;
        case kIdSwitch: ToggleStartup(); return 0;
        case kIdTab:
        case kIdTab + 1:
        case kIdTab + 2:
          ShowPage(LOWORD(wp) - kIdTab);
          return 0;
        case kIdAiCheck: CheckAi(); return 0;
        case kIdAiSignIn: SignIn(); return 0;
        case kIdAiLink:
          if (HIWORD(wp) == STN_CLICKED) ShellExecuteW(hwnd_, L"open", kClaudeSetupUrl, nullptr, nullptr, SW_SHOWNORMAL);
          return 0;
        case kIdUpdButton:
          if (update_ == Update::Ready || update_ == Update::Busy) {
            if (onUpdateRestart) onUpdateRestart();
          } else if (update_ != Update::Checking && onUpdateCheck) {
            onUpdateCheck();
          }
          return 0;
        case kIdUpdSwitch:
        case kIdUpdLabel:
          if (LOWORD(wp) == kIdUpdLabel && HIWORD(wp) != STN_CLICKED) return 0;
          autoUpdate = !autoUpdate;
          InvalidateRect(updSwitch_, nullptr, TRUE);
          if (onAutoUpdate) onAutoUpdate(autoUpdate);
          return 0;
        case kIdAmbSwitch:
        case kIdAmbLabel:
          if (LOWORD(wp) == kIdAmbLabel && HIWORD(wp) != STN_CLICKED) return 0;
          ambient = !ambient;
          InvalidateRect(ambSwitch_, nullptr, TRUE);
          if (onAmbient) onAmbient(ambient);
          return 0;
        case kIdStartupLabel:
          if (HIWORD(wp) == STN_CLICKED) ToggleStartup();
          return 0;
        case kIdLink:
          if (HIWORD(wp) == STN_CLICKED) ShellExecuteW(hwnd_, L"open", kConsoleUrl, nullptr, nullptr, SW_SHOWNORMAL);
          return 0;
      }
      break;
    case WM_APP_AI: {
      auto* r = reinterpret_cast<EngineStatus*>(lp);
      if (static_cast<int>(wp) == aiGen_) {
        claude_ = r[0];
        codex_ = r[1];
        aiChecked_ = true;
        aiChecking_ = false;
        ShowAi();
        if (onAiStatus) onAiStatus(claude_);
        InvalidateRect(hwnd_, nullptr, TRUE);
      }
      delete[] r;
      return 0;
    }
    case WM_APP_SIGNED_IN:
      signingIn_ = false;
      CheckAi();
      return 0;
    case WM_APP_CHECKED:
      OnChecked(static_cast<int>(wp & 0xFF), static_cast<int>(lp), static_cast<int>(wp >> 8));
      return 0;
    case WM_DPICHANGED: {
      dpi_ = HIWORD(wp);
      const RECT* s = reinterpret_cast<const RECT*>(lp);
      SetWindowPos(hwnd_, nullptr, s->left, s->top, s->right - s->left, s->bottom - s->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      MakeFonts();
      Layout();
      return 0;
    }
    case WM_CLOSE:
      Close();
      return 0;
    case WM_DESTROY:
      Wipe(pendingKey_);
      return 0;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace pebble
