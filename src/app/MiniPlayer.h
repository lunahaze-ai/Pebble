#pragma once
// The music, on Pebble's own toolbar, in two pieces, neither of which reaches past the toolbar's outline or
// changes its size: a round button next to the voice button (`button`), with a thin ring for how far along
// the song is, and a strip over the toolbar's words with the title, next and pause, there while you point
// at the button and for a moment when a song starts or the pause key is pressed.
// Each is a window of its own, so Windows can leave it out of screenshots, recordings and shared screens:
// you see it, and captures show the toolbar exactly as it is without music.
#include <windows.h>

#include <functional>
#include <string>

#include "../ui/Gfx.h"

namespace pebble {

// Everything it shows. Lengths are in Pebble's units; scale turns them into pixels.
struct MiniLook {
  bool button = false;      // the round button: x is its centre, and w doesn't matter
  bool right = true;        // Pebble is docked right
  int x = 0, midY = 0;      // screen px: the strip's left end, and the middle of the toolbar
  float scale = 1;
  float w = 0;              // the strip's length
  float alpha = 0;
  bool song = false, playing = false, starting = false, still = false;
  std::wstring title;
  std::wstring key;         // the pause key's name, shown when you point at pause
};

class MiniPlayer {
 public:
  static constexpr float kH = 40;
  ~MiniPlayer();

  std::function<void()> onOpen, onToggle, onNext, onMenu;
  std::function<void()> onHover;       // the pointer came or went
  std::function<float()> progress;     // 0..1 of the song

  void Show(const MiniLook& look);  // alpha 0 hides it
  void Hide();
  void Close();
  void Raise();                        // above Pebble
  bool Visible() const { return hwnd_ && IsWindowVisible(hwnd_); }
  bool Available() const { return !blocked_; }  // false where Windows can't leave it out of captures
  bool Hovered() const { return over_ != Part::None; }
  bool Contains(POINT pt) const;       // on the drawn shape
  HWND hwnd() const { return hwnd_; }
  bool Private() const;
  void SetPrivate(bool on);            // off only while the self-test takes its pictures
  enum class Part { None, Open, Pause, Next };
  void Point(Part p);                  // what the pointer is on
  POINT PartAt(Part p) const;          // its middle, on screen

 private:
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
  LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);
  bool Create();
  void Draw();
  void Present();                      // puts what was drawn on screen
  float X(float d) const;              // d: distance from the ring's side
  Part Hit(int x, int y) const;

  HWND hwnd_ = nullptr;
  MiniLook look_;
  Part over_ = Part::None, down_ = Part::None;
  bool tracking_ = false, blocked_ = false, ticking_ = false;
  int pw_ = 0, ph_ = 0;
  Gfx gfx_;
  HDC dc_ = nullptr;
  HBITMAP dib_ = nullptr;
  HGDIOBJ old_ = nullptr;
  int dibW_ = 0, dibH_ = 0;
  ComPtr<ID2D1DCRenderTarget> rt_;
};

}  // namespace pebble
