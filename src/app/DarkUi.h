#pragma once
// The pieces Pebble's own windows (Task details, Settings) share, so they read like the list does:
// rounded buttons in three weights, rounded text fields that light up when typed in, and dark menus.
#include <windows.h>
#include <commctrl.h>

#include <cstdint>
#include <initializer_list>
#include <vector>

struct ID2D1DCRenderTarget;

namespace pebble::darkui {

// Native popup menus (the task menu, the tray menu, the list picker) drawn dark. Call once at start.
void EnableDarkMenus();

enum class Button {
  Primary,    // the one action the window is for: accent fill
  Secondary,  // everything else: a raised card
  Danger,     // removes something: quiet coral text, coral edge only while pressed or focused
};
// The windows' own slim frame: Windows keeps the shadow, rounded corners and moving; the title bar is
// drawn by the window itself. StyleFrame once after creation; HandleFrame first in the window procedure
// (true: out is the answer). header: the height, in pixels, the window can be moved by.
void StyleFrame(HWND h);
bool HandleFrame(HWND h, UINT msg, WPARAM wp, LPARAM lp, int header, LRESULT& out);

// Lets an owner-drawn button light up while it is pointed at.
void TrackHover(HWND button);

// What an empty text field suggests, in a grey that can be read (Windows' own cue is too dim here).
// text must outlive the field.
void SetHint(HWND edit, const wchar_t* text);

// Rounded groups and hairlines behind the controls.
constexpr uint32_t GroupFill = 0x1A1F2D, GroupEdge = 0x282E40, FieldOff = 0x191D2A;
struct Panel {
  RECT r;
  uint32_t fill, edge;
  float radius;
};
void PaintPanels(HWND parent, HDC dc, const std::vector<Panel>& panels, const std::vector<RECT>& lines, UINT dpi);

// One choice of a segmented control; the track behind it is a Panel filled with base::Field.
struct Segment {
  bool on = false;
  uint32_t dot = 0;   // a small mark before the word
  int bars = 0;       // or the list's signal bars, 1..3
  uint32_t barsCol = 0;
};
void DrawSegment(const DRAWITEMSTRUCT* d, const Segment& s, HFONT font, HFONT strong, UINT dpi);
void DrawChip(const DRAWITEMSTRUCT* d, bool on, HFONT font, uint32_t bg, UINT dpi);
void DrawSwitch(const DRAWITEMSTRUCT* d, bool on, uint32_t bg, UINT dpi);
void DrawClose(const DRAWITEMSTRUCT* d, uint32_t bg, UINT dpi);
// A field-like button with its text and a chevron: opens a menu.
void DrawPicker(const DRAWITEMSTRUCT* d, HFONT font, uint32_t bg, UINT dpi);

// Draws an owner-drawn BUTTON (BS_OWNERDRAW) in Pebble's style. bg: the window's background colour.
// dpi: the window's DPI.
void DrawButton(const DRAWITEMSTRUCT* d, Button kind, HFONT font, uint32_t bg, UINT dpi);

// A trackbar's NM_CUSTOMDRAW: a thin track filled in cyan up to a round thumb.
LRESULT DrawSlider(NMCUSTOMDRAW* cd, uint32_t bg, UINT dpi);
// The one DC render target for the UI thread, bound to rc of dc (one pixel is one unit). Null on failure.
ID2D1DCRenderTarget* Target(HDC dc, const RECT& rc);

// Text fields: an EDIT without a border sits inside a rounded frame the parent paints. The EDIT is
// placed inset in the frame by FieldInset; PaintFields draws every frame (the focused one in the
// accent colour) on the parent's DC, behind the children.
RECT FieldInset(RECT frame, UINT dpi);
void PaintFields(HWND parent, HDC dc, std::initializer_list<HWND> fields, UINT dpi, HWND quiet = nullptr);  // quiet: framed only while typed in
// The frame around an inset field, in the parent's client coordinates (to invalidate on focus changes).
RECT FieldFrame(HWND field, UINT dpi);

}  // namespace pebble::darkui
