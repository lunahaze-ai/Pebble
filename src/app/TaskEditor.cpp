#include "TaskEditor.h"

#include "DarkUi.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>

#include "../model/Format.h"
#include "../ui/Theme.h"

namespace pebble {

namespace {

constexpr wchar_t kClass[] = L"PebbleTaskDetails";
constexpr float kW = 356, kPad = 16, kHeader = 40;
constexpr float kCol = 98, kColW = kW - kPad - kCol;  // names on the left, their values from here
constexpr int kIdTitle = 201, kIdSeg = 210 /*210..215*/, kIdDue = 220, kIdStart = 221, kIdPlan = 222,
              kIdChip = 230 /*230..234*/, kIdList = 240, kIdDelete = 241, kIdClose = 242;
constexpr const wchar_t* kSegNames[2][3] = {{L"High", L"Medium", L"Low"}, {L"Auto", L"Urgent", L"Not urgent"}};
constexpr const wchar_t* kChipNames[] = {L"Today", L"Tomorrow", L"This week", L"Next week", L"Clear"};
constexpr const wchar_t* kChipWords[] = {L"today", L"tomorrow", L"this week", L"next week", L""};
constexpr const wchar_t* kLabels[] = {L"Priority", L"Urgency", L"Deadline", L"Starts", L"Plan for", L"List"};
constexpr const wchar_t* kCue[] = {L"fri 5pm, 12/31 or next week", L"mon or 1/4", L"today 3pm or sat"};

COLORREF Rgb(uint32_t c) { return RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

std::wstring Text(HWND h) {
  const int n = GetWindowTextLengthW(h);
  std::wstring s(n, L'\0');
  if (n) GetWindowTextW(h, s.data(), n + 1);
  return Trim(s);
}

}  // namespace

TaskEditor::~TaskEditor() {
  Close();
  for (HFONT f : {body_, strong_, small_, titleFont_, tiny_})
    if (f) DeleteObject(f);
  if (bg_) DeleteObject(bg_);
  if (field_) DeleteObject(field_);
  if (off_) DeleteObject(off_);
}

int TaskEditor::Px(float dip) const { return static_cast<int>(std::lround(dip * dpi_ / 96.f)); }

void TaskEditor::Show(HWND owner, HICON icon, int taskId, RECT beside, bool dockedRight) {
  icon_ = icon;
  if (hwnd_ && id_ != taskId) {  // switching tasks: whatever was typed for the last one is kept first
    CommitTitle();
    for (int i = 0; i < 3; ++i) CommitWhen(i);
  }
  const bool other = id_ != taskId || !hwnd_;
  id_ = taskId;
  if (!hwnd_) Create(owner);
  if (!hwnd_) return;
  Refresh(other);  // first: it decides how tall the window is
  if (!hwnd_) return;
  RECT wr;
  GetWindowRect(hwnd_, &wr);
  const int w = wr.right - wr.left, h = wr.bottom - wr.top, gap = Px(12);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(MonitorFromRect(&beside, MONITOR_DEFAULTTONEAREST), &mi);
  const RECT& wa = mi.rcWork;
  int x = dockedRight ? beside.left - w - gap : beside.right + gap;
  x = std::clamp(x, static_cast<int>(wa.left), static_cast<int>(wa.right) - w);
  const int y = std::clamp(static_cast<int>(beside.top), static_cast<int>(wa.top), static_cast<int>(wa.bottom) - h);
  SetWindowPos(hwnd_, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  ShowWindow(hwnd_, SW_SHOW);
  SetForegroundWindow(hwnd_);
  SetFocus(title_);
  SendMessageW(title_, EM_SETSEL, static_cast<WPARAM>(-1), 0);  // caret at the end, nothing selected
}

void TaskEditor::Close() {
  if (!hwnd_) return;
  CommitTitle();
  for (int i = 0; i < 3; ++i) CommitWhen(i);
  DestroyWindow(hwnd_);
}

void TaskEditor::Create(HWND owner) {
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
  if (!bg_) bg_ = CreateSolidBrush(Rgb(theme::base::Surface));
  if (!off_) off_ = CreateSolidBrush(Rgb(darkui::FieldOff));
  if (!field_) field_ = CreateSolidBrush(Rgb(theme::base::Field));
  dpi_ = owner ? GetDpiForWindow(owner) : 96;
  const DWORD style = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
  // Owned by Pebble, so it has no taskbar button; a normal caption (a tool window's close button
  // showed red at rest in dark mode).
  const DWORD ex = WS_EX_CONTROLPARENT;
  hwnd_ = CreateWindowExW(ex, kClass, L"Task details", style, 0, 0, Px(kW), Px(480), owner,  // Layout fits it
                          nullptr, inst, this);
  if (!hwnd_) return;
  darkui::StyleFrame(hwnd_);
  if (icon_) {
    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon_));
    SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon_));
  }

  auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD st, int id, DWORD exStyle = 0) {
    return CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | st, 0, 0, 10, 10, hwnd_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
  };
  heading_ = make(L"STATIC", L"Task details", SS_LEFT, 0);
  title_ = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kIdTitle);
  SendMessageW(title_, EM_LIMITTEXT, 500, 0);
  darkui::SetHint(title_, L"Task name");
  for (int i = 0; i < 6; ++i) label_[i] = make(L"STATIC", kLabels[i], SS_LEFT, 0);
  for (int i = 0; i < 3; ++i) {
    aiTag_[i] = make(L"STATIC", L"AI", SS_CENTER, 0);
    ShowWindow(aiTag_[i], SW_HIDE);
  }
  for (int g = 0; g < 2; ++g)
    for (int i = 0; i < 3; ++i)
      seg_[g][i] = make(L"BUTTON", kSegNames[g][i], WS_TABSTOP | BS_OWNERDRAW | (i == 0 ? WS_GROUP : 0),
                        kIdSeg + g * 3 + i);
  reason_ = make(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 0);
  dueEdit_ = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | WS_GROUP, kIdDue);
  startEdit_ = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kIdStart);
  planEdit_ = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kIdPlan);
  HWND edits[3] = {dueEdit_, startEdit_, planEdit_};
  for (int i = 0; i < 3; ++i) {
    darkui::SetHint(edits[i], kCue[i]);
    SendMessageW(edits[i], EM_LIMITTEXT, 60, 0);
    hint_[i] = make(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 0);
  }
  for (int i = 0; i < 5; ++i) chip_[i] = make(L"BUTTON", kChipNames[i], WS_TABSTOP | BS_OWNERDRAW, kIdChip + i);
  list_ = make(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW | WS_GROUP, kIdList);
  footer_ = make(L"STATIC", L"Saves as you go", SS_RIGHT, 0);
  delete_ = make(L"BUTTON", L"Delete", WS_TABSTOP | BS_OWNERDRAW, kIdDelete);
  done_ = make(L"BUTTON", L"Done", WS_TABSTOP | BS_OWNERDRAW, IDOK);
  close_ = make(L"BUTTON", L"Close", WS_TABSTOP | BS_OWNERDRAW, kIdClose);
  for (auto& g : seg_)
    for (HWND b : g) darkui::TrackHover(b);
  for (HWND b : chip_) darkui::TrackHover(b);
  for (HWND b : {list_, delete_, done_, close_}) darkui::TrackHover(b);
  for (HWND e : {title_, dueEdit_, startEdit_, planEdit_}) SetWindowTheme(e, L"DarkMode_CFD", nullptr);
  MakeFonts();
  Layout();
}

void TaskEditor::MakeFonts() {
  for (HFONT* f : {&body_, &strong_, &small_, &titleFont_, &tiny_})
    if (*f) DeleteObject(*f), *f = nullptr;
  auto font = [&](float px, int weight, const wchar_t* face) {
    return CreateFontW(-Px(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
  };
  body_ = font(12.5f, FW_NORMAL, L"Segoe UI Variable Text");
  strong_ = font(12.5f, FW_SEMIBOLD, L"Segoe UI Variable Text");
  small_ = font(11.5f, FW_NORMAL, L"Segoe UI Variable Text");
  tiny_ = font(10.f, FW_SEMIBOLD, L"Segoe UI Variable Text");
  titleFont_ = font(16.f, FW_SEMIBOLD, L"Segoe UI Variable Display");
  auto set = [](HWND h, HFONT f) { SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE); };
  set(title_, titleFont_);
  set(heading_, small_);
  for (HWND l : label_) set(l, body_);
  for (HWND t : aiTag_) set(t, tiny_);
  for (HWND e : {dueEdit_, startEdit_, planEdit_, list_, delete_}) set(e, body_);
  for (HWND hnt : hint_) set(hnt, small_);
  for (HWND h : {reason_, footer_}) set(h, small_);
  for (HWND e : {title_, dueEdit_, startEdit_, planEdit_})
    SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
}

void TaskEditor::PlaceField(HWND h, float x, float y, float w, float hgt) {
  const RECT in = darkui::FieldInset(RECT{Px(x), Px(y), Px(x + w), Px(y + hgt)}, dpi_);
  SetWindowPos(h, nullptr, in.left, in.top, in.right - in.left, in.bottom - in.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

// One row for each thing about the task: its name on the left, its value on the right.
void TaskEditor::Layout() {
  auto place = [&](HWND h, float x, float y, float w, float hgt) {
    SetWindowPos(h, nullptr, Px(x), Px(y), Px(w), Px(hgt), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
  };
  lines_.clear();
  HDC dc = GetDC(hwnd_);
  HGDIOBJ of = SelectObject(dc, body_);
  auto wide = [&](const wchar_t* t) {
    SIZE sz{};
    GetTextExtentPoint32W(dc, t, static_cast<int>(wcslen(t)), &sz);
    return sz.cx * 96.f / dpi_;
  };
  auto name = [&](int i, float y, float h, HWND tag = nullptr) {
    place(label_[i], kPad, y + h / 2 - 9, tag ? wide(kLabels[i]) + 2 : kCol - kPad - 4, 18);
    if (tag) place(tag, kPad + wide(kLabels[i]) + 6, y + h / 2 - 6, 14, 13);
  };
  auto line = [&](float y) { lines_.push_back({Px(kPad), Px(y), Px(kW - kPad), Px(y) + 1}); };

  place(heading_, kPad, 13, 160, 16);
  place(close_, kW - 8 - 26, 8, 26, 26);
  PlaceField(title_, kPad - 9, kHeader, kW - 2 * kPad + 18, 34);  // its words line up with the names below
  float y = kHeader + 44;
  constexpr float kSegs[2][3] = {{0.32f, 0.38f, 0.30f}, {0.28f, 0.34f, 0.38f}};
  for (int g = 0; g < 2; ++g) {
    track_[g] = {Px(kCol), Px(y), Px(kCol + kColW), Px(y + 28)};
    float x = kCol + 2;
    for (int i = 0; i < 3; ++i) {
      const float w = (kColW - 4) * kSegs[g][i];
      place(seg_[g][i], x, y + 2, w, 24);
      x += w;
    }
    name(g, y, 28, g == 0 ? aiTag_[0] : nullptr);
    y += 28 + (g == 0 ? 8 : 4);
  }
  place(reason_, kCol + 2, y, kColW - 2, 16);
  y += 26;
  line(y);
  y += 11;
  name(2, y, 30, aiTag_[1]);
  PlaceField(dueEdit_, kCol, y, kColW, 30);
  y += 33;
  place(hint_[0], kCol + 2, y + 2, kColW - 46, 16);
  place(chip_[4], kCol + kColW - 42, y, 42, 20);
  y += 24;
  // The shortcuts share the row, each as wide as its word needs.
  SelectObject(dc, small_);
  float words = 0;
  for (int i = 0; i < 4; ++i) words += wide(kChipNames[i]);
  const float extra = (kColW - 12 - words) / 4;
  float x = kCol;
  for (int i = 0; i < 4; ++i) {
    const float w = wide(kChipNames[i]) + extra;
    place(chip_[i], x, y, w, 24);
    x += w + 4;
  }
  y += 34;
  SelectObject(dc, body_);
  for (HWND h : {label_[3], startEdit_, hint_[1]}) ShowWindow(h, period_ ? SW_SHOWNA : SW_HIDE);
  if (period_) {
    name(3, y, 30);
    PlaceField(startEdit_, kCol, y, kColW, 30);
    place(hint_[1], kCol + 2, y + 34, kColW - 2, 16);
    y += 58;
  }
  name(4, y, 30);
  PlaceField(planEdit_, kCol, y, kColW, 30);
  place(hint_[2], kCol + 2, y + 34, kColW - 2, 16);
  y += 60;
  line(y);
  y += 11;
  name(5, y, 30, aiTag_[2]);
  place(list_, kCol, y, kColW, 30);
  SelectObject(dc, of);
  ReleaseDC(hwnd_, dc);
  y += 41;
  line(y);
  y += 10;
  place(delete_, kPad - 10, y, 60, 28);  // its word, not its edge, lines up
  place(done_, kW - kPad - 64, y, 64, 28);
  place(footer_, kCol, y + 6, kW - kPad - 64 - 12 - kCol, 16);
  y += 28 + 12;
  RECT wr{};
  GetWindowRect(hwnd_, &wr);
  if (wr.bottom - wr.top != Px(y) || wr.right - wr.left != Px(kW)) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
    const int top = std::max<int>(mi.rcWork.top, std::min<int>(wr.top, mi.rcWork.bottom - Px(y)));
    SetWindowPos(hwnd_, nullptr, wr.left, top, Px(kW), Px(y), SWP_NOZORDER | SWP_NOACTIVATE);
  }
}

void TaskEditor::Refresh(bool reload) {
  if (!hwnd_ || !get) return;
  const Task* t = get(id_);
  if (!t) {  // deleted (or undone away): nothing left to edit
    DestroyWindow(hwnd_);
    return;
  }
  loading_ = true;
  // Text being typed for this task stays; another task's text never does.
  if (fieldsFor_ != id_) reload = true;
  const HWND focus = reload ? nullptr : GetFocus();
  if (focus != title_ && Text(title_) != t->title) SetWindowTextW(title_, t->title.c_str());
  for (int i = 0; i < 3; ++i) {
    const HWND e = i == 0 ? dueEdit_ : i == 1 ? startEdit_ : planEdit_;
    if (focus != e) SetWhenText(i);
  }
  fieldsFor_ = id_;
  const LocalTime n = now ? now() : LocalTime{};
  SetWindowTextW(reason_, UrgencyReason(*t, n).c_str());
  ShowWindow(aiTag_[0], (t->aiSet & kSetPriority) ? SW_SHOWNA : SW_HIDE);
  ShowWindow(aiTag_[1], (t->aiSet & kSetDue) ? SW_SHOWNA : SW_HIDE);
  ShowWindow(aiTag_[2], (t->aiSet & kSetCategory) ? SW_SHOWNA : SW_HIDE);
  if (period_ == (t->repeat != 0)) {
    period_ = !t->repeat;
    Layout();
    InvalidateRect(hwnd_, nullptr, TRUE);
  }
  ShowWindow(chip_[4], t->hasDue ? SW_SHOWNA : SW_HIDE);  // nothing to clear otherwise
  EnableWindow(startEdit_, t->hasDue && !t->repeat);  // a period needs a deadline to end at
  std::wstring listName = L"Inbox";
  for (auto& l : lists)
    if (l.first == t->category) listName = l.second;
  SetWindowTextW(list_, listName.c_str());
  InvalidateRect(list_, nullptr, FALSE);
  for (auto& g : seg_)
    for (HWND b : g) InvalidateRect(b, nullptr, FALSE);
  for (HWND c : chip_) InvalidateRect(c, nullptr, FALSE);
  loading_ = false;
}

void TaskEditor::SetWhenText(int which) {
  const Task* t = get ? get(id_) : nullptr;
  if (!t) return;
  std::wstring s;
  // A repeating task's day follows its repeat, so only its time is shown to edit.
  if (which == 0 && t->hasDue)
    s = t->repeat && t->hasDueTime ? FormatClock(t->dueMinute) : WhenText(t->dueDay, t->hasDueTime, t->dueMinute);
  if (which == 1 && t->hasStart) s = WhenText(t->startDay, false, 0);
  if (which == 2 && t->hasDay)
    s = t->repeat && t->hasTime ? FormatClock(t->minute) : WhenText(t->day, t->hasTime, t->minute);
  const HWND e = which == 0 ? dueEdit_ : which == 1 ? startEdit_ : planEdit_;
  const bool was = loading_;
  loading_ = true;
  SetWindowTextW(e, s.c_str());
  loading_ = was;
  shown_[which] = s;
  hintBad_[which] = false;
  const LocalTime n = now ? now() : LocalTime{};
  // The hints add what the field doesn't say: time left, how far into the period, when.
  std::wstring hint;
  if (which == 0) {
    const int64_t left = t->dueDay - n.day;
    hint = !t->hasDue ? L"No deadline"
           : IsPastDue(*t, n) || left <= 1 ? DeadlineLabel(*t, n)
           : std::to_wstring(left) + L" days left";
  }
  if (which == 1) {
    if (!t->hasDue) {
      hint = L"Set a deadline first";
    } else {
      const int64_t from = PeriodStartDay(*t), span = t->dueDay - from + 1, at = n.day - from + 1;
      hint = at < 1 ? L"Starts in " + std::to_wstring(1 - at) + (1 - at == 1 ? L" day" : L" days")
           : at > span ? L"Period over"
                       : L"Day " + std::to_wstring(at) + L" of " + std::to_wstring(span);
      if (!t->hasStart) hint += L", from when added";
    }
  }
  if (which == 2) {
    const int64_t d = t->day - n.day;
    hint = !t->hasDay ? L"Not planned" : d == 0 ? L"Today" : d == 1 ? L"Tomorrow" : d < 0 ? L"Was planned earlier"
         : L"In " + std::to_wstring(d) + L" days";
  }
  if (t->repeat) {
    if (which == 1) hint = L"Repeats, so it has no period";
    else if (which == 0 ? t->hasDue : t->hasDay) hint = RepeatLabel(t->repeat);
  }
  SetWindowTextW(hint_[which], hint.c_str());
  InvalidateRect(hint_[which], nullptr, TRUE);
}

void TaskEditor::UpdateHint(int which) {
  const HWND e = which == 0 ? dueEdit_ : which == 1 ? startEdit_ : planEdit_;
  const std::wstring s = Text(e);
  const LocalTime n = now ? now() : LocalTime{};
  std::wstring hint;
  bool bad = false;
  if (s.empty()) {
    hint = which == 0 ? L"No deadline" : which == 1 ? L"From when it was added" : L"Not planned";
  } else {
    int64_t day = 0;
    bool hasTime = false;
    int minute = 0;
    if (ReadWhen(s, n.day, day, hasTime, minute)) {
      hint = FormatDate(day, L"dddd, MMM d");
      if (hasTime && which != 1) hint += L", " + FormatClock(minute);
    } else {
      hint = L"Try fri, 12/31 or tomorrow 5pm";
      bad = true;
    }
  }
  hintBad_[which] = bad;
  SetWindowTextW(hint_[which], hint.c_str());
  InvalidateRect(hint_[which], nullptr, TRUE);
}

void TaskEditor::Apply(int fields, const Change& change, const std::wstring& label) {
  if (edit) edit(id_, fields, change, label);
  Refresh();
}

void TaskEditor::CommitTitle() {
  if (!hwnd_ || !get) return;
  if (fieldsFor_ != id_) return;  // the box still holds another task's title
  const Task* t = get(id_);
  const std::wstring s = Text(title_);
  if (!t || s.empty() || s == t->title) {
    if (t && s.empty()) SetWindowTextW(title_, t->title.c_str());  // a task keeps a name
    return;
  }
  Apply(0, [s](Task& x) { x.title = s; }, L"Renamed");
}

void TaskEditor::CommitWhen(int which) {
  if (!hwnd_ || !get || fieldsFor_ != id_) return;
  const Task* t = get(id_);
  if (!t) return;
  const HWND e = which == 0 ? dueEdit_ : which == 1 ? startEdit_ : planEdit_;
  const std::wstring s = Text(e);
  if (s == shown_[which]) return;
  const LocalTime n = now ? now() : LocalTime{};
  if (s.empty()) {
    if (which == 0)
      Apply(kSetDue | kSetStart, [](Task& x) { x.hasDue = x.hasDueTime = x.hasStart = false; }, L"No deadline");
    else if (which == 1)
      Apply(kSetStart, [](Task& x) { x.hasStart = false; }, L"Period starts when added");
    else
      Apply(kSetWhen, [](Task& x) { x.hasDay = x.hasTime = false; }, L"Not planned");
    return;
  }
  int64_t day = 0;
  bool hasTime = false;
  int minute = 0;
  if (!ReadWhen(s, n.day, day, hasTime, minute)) {
    UpdateHint(which);  // says what it can read; nothing is saved
    return;
  }
  const std::wstring every = t->repeat ? RepeatLabel(t->repeat) : L"";
  if (which == 0) {
    Apply(kSetDue, [=](Task& x) {
      x.hasDue = true, x.dueDay = day, x.hasDueTime = hasTime, x.dueMinute = hasTime ? minute : 0;
      if (x.hasStart && x.startDay > day) x.hasStart = false;
    }, !t->repeat ? L"Due " + FormatDayLabel(day, n.day) : hasTime ? every + L", by " + FormatClock(minute) : every);
  } else if (which == 1) {
    if (!t->hasDue || day > t->dueDay) {
      SetWindowTextW(hint_[1], t->hasDue ? L"Starts after the deadline" : L"Set a deadline first");
      hintBad_[1] = true;
      InvalidateRect(hint_[1], nullptr, TRUE);
      return;
    }
    Apply(kSetStart, [=](Task& x) { x.hasStart = true, x.startDay = day; }, L"Period starts " + FormatDayLabel(day, n.day));
  } else {
    Apply(kSetWhen, [=](Task& x) { x.hasDay = true, x.day = day, x.hasTime = hasTime, x.minute = hasTime ? minute : 0; },
          !t->repeat ? L"Planned for " + FormatDayLabel(day, n.day) : hasTime ? every + L", at " + FormatClock(minute) : every);
  }
}

std::wstring TaskEditor::TitleText() const { return title_ ? Text(title_) : L""; }

std::wstring TaskEditor::DueHint() const {
  wchar_t b[256] = L"";
  if (hint_[0]) GetWindowTextW(hint_[0], b, 256);
  return b;
}

std::wstring TaskEditor::UrgencyText() const {
  wchar_t b[256] = L"";
  if (reason_) GetWindowTextW(reason_, b, 256);
  return b;
}

bool TaskEditor::ChipOn(int i) const {
  const Task* t = get ? get(id_) : nullptr;
  if (!t || !now || i == 4) return false;
  int64_t day = 0;
  return t->hasDue && !t->hasDueTime && ReadDayWords(kChipWords[i], now().day, day) && day == t->dueDay;
}

void TaskEditor::PickList() {
  const Task* t = get ? get(id_) : nullptr;
  if (!t) return;
  HMENU m = CreatePopupMenu();
  for (size_t i = 0; i < lists.size() && i < 200; ++i)
    AppendMenuW(m, MF_STRING | MFT_RADIOCHECK | (lists[i].first == t->category ? MF_CHECKED : 0),
                static_cast<UINT_PTR>(i + 1), lists[i].second.c_str());
  RECT r{};
  GetWindowRect(list_, &r);
  const UINT cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY, r.left, r.bottom + Px(4),
                                    hwnd_, nullptr);
  DestroyMenu(m);
  if (cmd >= 1 && cmd <= lists.size()) {
    const auto l = lists[cmd - 1];
    if (l.first != t->category) Apply(kSetCategory, [l](Task& x) { x.category = l.first; }, L"Moved to " + l.second);
  }
}

LRESULT CALLBACK TaskEditor::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* self = static_cast<TaskEditor*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = h;
  }
  auto* self = reinterpret_cast<TaskEditor*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (msg == WM_NCDESTROY) {
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    if (self) self->hwnd_ = nullptr, self->fieldsFor_ = 0;
    return DefWindowProcW(h, msg, wp, lp);
  }
  return self && self->hwnd_ == h ? self->Handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT TaskEditor::Handle(UINT msg, WPARAM wp, LPARAM lp) {
  if (LRESULT out = 0; darkui::HandleFrame(hwnd_, msg, wp, lp, Px(kHeader), out)) return out;
  switch (msg) {
    case WM_ERASEBKGND: {
      RECT rc;
      GetClientRect(hwnd_, &rc);
      HDC dc = reinterpret_cast<HDC>(wp);
      FillRect(dc, &rc, bg_);
      darkui::PaintPanels(hwnd_, dc, {{track_[0], theme::base::Field, darkui::GroupEdge, 8},
                                      {track_[1], theme::base::Field, darkui::GroupEdge, 8}}, lines_, dpi_);
      darkui::PaintFields(hwnd_, dc, {title_, dueEdit_, startEdit_, planEdit_}, dpi_, title_);
      return 1;
    }
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(wp);
      const HWND c = reinterpret_cast<HWND>(lp);
      COLORREF text = Rgb(theme::TextSecondary);
      if (c == startEdit_ || c == dueEdit_ || c == planEdit_) {  // switched off: as quiet as its frame
        SetTextColor(dc, Rgb(theme::TextTertiary));
        SetBkColor(dc, Rgb(darkui::FieldOff));
        return reinterpret_cast<LRESULT>(off_);
      }
      for (HWND t : aiTag_)
        if (c == t) text = Rgb(theme::Accent);
      for (int i = 0; i < 3; ++i)
        if (c == hint_[i] && hintBad_[i]) text = Rgb(theme::Overdue);
      if (c == footer_) text = Rgb(theme::TextTertiary);
      if (c == reason_ && get) {
        const Task* t = get(id_);
        if (t && now && IsUrgent(*t, now())) text = Rgb(theme::UrgentCol);
      }
      SetTextColor(dc, text);
      SetBkColor(dc, Rgb(theme::base::Surface));
      return reinterpret_cast<LRESULT>(bg_);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
      HDC dc = reinterpret_cast<HDC>(wp);
      SetTextColor(dc, Rgb(theme::TextPrimary));
      if (reinterpret_cast<HWND>(lp) == title_ && GetFocus() != title_) {  // reads as a heading until clicked
        SetBkColor(dc, Rgb(theme::base::Surface));
        return reinterpret_cast<LRESULT>(bg_);
      }
      SetBkColor(dc, Rgb(theme::base::Field));
      return reinterpret_cast<LRESULT>(field_);
    }
    case WM_DRAWITEM: {
      const auto* d = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
      if (d->hwndItem == done_) return darkui::DrawButton(d, darkui::Button::Primary, strong_, theme::base::Surface, dpi_), TRUE;
      if (d->hwndItem == delete_) return darkui::DrawButton(d, darkui::Button::Danger, body_, theme::base::Surface, dpi_), TRUE;
      if (d->hwndItem == close_) return darkui::DrawClose(d, theme::base::Surface, dpi_), TRUE;
      if (d->hwndItem == list_) return darkui::DrawPicker(d, body_, theme::base::Surface, dpi_), TRUE;
      const Task* t = get ? get(id_) : nullptr;
      for (int i = 0; i < 3; ++i) {
        if (d->hwndItem == seg_[0][i]) {  // the same signal bars as the list
          const bool on = t && t->priority == 3 - i;
          const uint32_t bars = i == 0 ? theme::HighCol : on ? theme::TextPrimary : theme::TextSecondary;
          return darkui::DrawSegment(d, {.on = on, .bars = 3 - i, .barsCol = bars}, body_, strong_, dpi_), TRUE;
        }
        if (d->hwndItem == seg_[1][i]) {
          const bool on = t && t->urgency == i;
          return darkui::DrawSegment(d, {.on = on, .dot = on && i == 1 ? theme::UrgentCol : 0}, body_, strong_, dpi_), TRUE;
        }
      }
      for (int i = 0; i < 5; ++i)
        if (d->hwndItem == chip_[i]) return darkui::DrawChip(d, ChipOn(i), small_, theme::base::Surface, dpi_), TRUE;
      break;
    }
    case WM_SETCURSOR: {
      const HWND c = reinterpret_cast<HWND>(wp);
      bool hand = c == done_;
      for (auto& g : seg_)
        for (HWND b : g) hand = hand || c == b;
      for (HWND b : chip_) hand = hand || c == b;
      if (hand) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
      }
      break;
    }
    case WM_COMMAND: {
      const int id = LOWORD(wp), code = HIWORD(wp);
      if (id == IDOK) {
        Close();  // keeps what was typed, then closes
        return 0;
      }
      if (id == IDCANCEL || id == kIdClose) {
        Close();
        return 0;
      }
      if (id == kIdTitle && code == EN_KILLFOCUS) CommitTitle();
      if ((id == kIdDue || id == kIdStart || id == kIdPlan) && !loading_) {
        const int which = id - kIdDue;
        if (code == EN_CHANGE) UpdateHint(which);
        if (code == EN_KILLFOCUS) CommitWhen(which);
      }
      if (id >= kIdSeg && id < kIdSeg + 6 && code == BN_CLICKED) {
        const int g = (id - kIdSeg) / 3, i = (id - kIdSeg) % 3;
        if (g == 0) {
          const int p = 3 - i;
          Apply(kSetPriority, [p](Task& x) { x.priority = p; }, std::wstring(kSegNames[0][i]) + L" priority");
        } else {
          const wchar_t* labels[] = {L"Urgency: automatic", L"Marked urgent", L"Marked not urgent"};
          Apply(kSetUrgency, [i](Task& x) { x.urgency = i; }, labels[i]);
        }
        return 0;
      }
      if (id >= kIdChip && id < kIdChip + 5 && code == BN_CLICKED) {
        const int i = id - kIdChip;
        loading_ = true;
        SetWindowTextW(dueEdit_, i == 4 ? L"" : kChipWords[i]);
        loading_ = false;
        CommitWhen(0);
        SetWhenText(0);
        return 0;
      }
      if (id == kIdList && code == BN_CLICKED) {
        PickList();
        return 0;
      }
      if ((id == kIdTitle || id == kIdDue || id == kIdStart || id == kIdPlan) &&
          (code == EN_SETFOCUS || code == EN_KILLFOCUS)) {
        RECT fr = darkui::FieldFrame(reinterpret_cast<HWND>(lp), dpi_);
        InflateRect(&fr, 2, 2);
        InvalidateRect(hwnd_, &fr, TRUE);  // the frame lights up while typing
        InvalidateRect(reinterpret_cast<HWND>(lp), nullptr, TRUE);
      }
      if (id == kIdDelete) {
        const int victim = id_;
        DestroyWindow(hwnd_);  // nothing left to save
        if (onDelete) onDelete(victim);
        return 0;
      }
      break;
    }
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
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace pebble
