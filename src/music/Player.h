#pragma once
// Plays one song at a time from an https address, through Windows' own Media Foundation. No window and
// no browser. Pebble doesn't register with Windows' media controls, so no song name or play state
// appears on the lock screen, in the volume flyout or on the media keys. (Windows itself still lists
// Pebble in the volume mixer while there is sound, as it does for every app.)
#include <windows.h>

#include <string>

struct IMFMediaEngine;

namespace pebble {

class PlayerEvents;

class Player {
 public:
  enum Event { Started = 1, Ended = 2, Failed = 3 };
  ~Player() { Close(); }
  void Close();  // lets go of Media Foundation; must come before COM is shut down
  // Events arrive as msg with wParam = Event and lParam = the number Play returned.
  void SetTarget(HWND notify, UINT msg);
  int Play(const std::wstring& url);  // 0: Windows has no media features (some "N" editions)
  void Pause();
  void Resume();
  void Stop();
  void SetVolume(double v);  // 0..1, Pebble's own
  double Position() const;   // seconds

 private:
  bool Init();
  HWND notify_ = nullptr;
  UINT msg_ = 0;
  IMFMediaEngine* engine_ = nullptr;
  PlayerEvents* events_ = nullptr;
  bool tried_ = false, started_ = false;
  double volume_ = 0.35;
};

}  // namespace pebble
