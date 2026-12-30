#pragma once
// Music while you work: a miniature beside the list, smaller and quieter than the list itself. Say what you want to hear, pick a song, and
// it plays inside Pebble; the popover goes away when you click elsewhere and the music carries on.
// Only you see it: Windows leaves it out of screenshots, recordings and shared screens.
// Nothing is kept: not what you asked for, nor what you played. Only the volume is remembered.
#include <windows.h>
#include <commctrl.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../music/Player.h"
#include "../music/Songs.h"

struct ID2D1RenderTarget;
struct ID2D1SolidColorBrush;

namespace pebble {

class MusicWindow {
 public:
  ~MusicWindow();

  // Set by the app.
  std::function<void()> onHide;     // the popover closed
  std::function<void()> onChange;          // playing, paused, stopped, shown or hidden
  std::function<void(int percent)> onVolume;
  bool useAi = false;                      // ask Claude Code to choose the searches
  std::wstring claudeExe;                  // empty: the installed one
  bool offline = false;                    // self-test: no network, no sound, and it never takes focus
  bool reducedMotion = false;              // Windows has animations off
  int volume = 35;                         // percent

  // corner: its top right on screen when Pebble is docked right, else its top left.
  // up: corner is its bottom instead, and it grows upwards.
  void Show(HWND owner, POINT corner, bool dockedRight, bool up = false);
  void Hide(bool giveFocusBack = false);
  bool Visible() const { return hwnd_ && IsWindowVisible(hwnd_); }
  HWND hwnd() const { return hwnd_; }

  void Search(const std::wstring& prompt);
  void PlayAt(int i);     // a song in the list
  void TogglePlay();
  void Next();
  void Hold(bool on);     // the microphone is open: stay quiet until it closes
  bool HasSong() const { return !current_.id.empty(); }
  bool Playing() const { return HasSong() && !paused_; }

  bool Starting() const { return starting_; }
  float Progress() const { return current_.seconds ? static_cast<float>(At() / current_.seconds) : 0.f; }

  // Out of screenshots and screen sharing (always, except while the self-test takes its pictures).
  void SetPrivate(bool on);
  bool Private() const;

  // For the self-test and the live check.
  void ShowSongs(const SongResult& r);
  std::wstring StatusText() const { return status_; }
  const std::vector<Song>& songs() const { return songs_; }
  const Song& current() const { return current_; }
  double Position() const { return player_.Position(); }
  HWND field() const { return edit_; }
  HWND list() const { return list_; }

 private:
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
  static LRESULT CALLBACK ChildProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
  LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);
  void Create(HWND owner);
  void MakeFonts();
  void Layout();
  void SetStatus(const std::wstring& text, bool problem = false);
  void Start(const Song& s);
  void OnPlayer(int event, int song);
  void Skip();  // the current song can't be played
  void Changed();
  void Place();
  void Move();
  void OnMove();
  void OnPlayTick();
  void ShowNow();
  double At() const;       // seconds into the song
  int ListedNow() const;   // the current song's row, or -1
  bool CanGo() const;      // something new is typed
  std::wstring Prompt() const;
  bool Still() const { return reducedMotion || offline; }
  void PaintSelf(HDC dc);
  void DrawRow(const DRAWITEMSTRUCT* d);
  void DrawControl(const DRAWITEMSTRUCT* d);
  void Bars(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* b, float x, float cy, float f) const;
  LRESULT DrawVolume(NMCUSTOMDRAW* cd);
  int Px(float dip) const;

  HWND hwnd_ = nullptr, edit_ = nullptr, statusLabel_ = nullptr, list_ = nullptr, play_ = nullptr, next_ = nullptr,
       now_ = nullptr, slider_ = nullptr, go_ = nullptr;
  HWND moods_[4] = {};
  HWND hot_ = nullptr;     // the control under the pointer
  HWND before_ = nullptr;  // had the focus when the popover opened
  HFONT font_ = nullptr;
  HBRUSH bg_ = nullptr;
  uint32_t surface_ = 0;
  UINT dpi_ = 96;
  POINT at_{};
  bool dockedRight_ = true, up_ = false, moving_ = false;
  float alpha_ = 1, height_ = 0;  // as shown now
  int target_ = 0;                // the height it is easing to
  float lineY_ = 0;               // the progress line, 0 when there is none
  int donePx_ = -1, wheel_ = 0;

  std::shared_ptr<ClaudeCall> call_;
  int searchId_ = 0;
  bool searching_ = false;
  std::wstring asked_;  // what the songs on show answer
  std::wstring status_;
  bool problem_ = false;
  int hover_ = -1;

  std::vector<Song> songs_;  // on show
  std::vector<Song> queue_;  // playing from: the list the current song was picked in
  size_t queueAt_ = 0;
  Song current_;
  bool paused_ = false, held_ = false;
  bool starting_ = false;    // picked, not sounding yet
  int playing_ = 0;          // the player's number for the current song
  int failed_ = 0;           // songs in a row that wouldn't play
  Player player_;
};

}  // namespace pebble
