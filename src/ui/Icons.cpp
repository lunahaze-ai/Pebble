#include "Icons.h"

#include <algorithm>
#include <cmath>

#include "Assets.h"
#include "Theme.h"

namespace pebble {

namespace {
constexpr float kPi = 3.14159265f;

class Path {
 public:
  explicit Path(Gfx& g) : g_(g) {
    g.Factory()->CreatePathGeometry(&geo_);
    geo_->Open(&sink_);
  }
  Path& Begin(float x, float y, bool filled = false) {
    sink_->BeginFigure(D2D1::Point2F(x, y), filled ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
    return *this;
  }
  Path& To(float x, float y) {
    sink_->AddLine(D2D1::Point2F(x, y));
    return *this;
  }
  Path& Curve(float x1, float y1, float x2, float y2, float x3, float y3) {
    sink_->AddBezier(D2D1::BezierSegment(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), D2D1::Point2F(x3, y3)));
    return *this;
  }
  Path& Arc(float x, float y, float r, bool cw, bool large) {
    sink_->AddArc(D2D1::ArcSegment(D2D1::Point2F(x, y), D2D1::SizeF(r, r), 0,
                                   cw ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                   large ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    return *this;
  }
  Path& End(bool close = false) {
    sink_->EndFigure(close ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    return *this;
  }
  void Stroke(uint32_t rgb, float a, float w) {
    Finish();
    g_.Rt()->DrawGeometry(geo_.Get(), g_.Brush(rgb, a), w, g_.Round());
  }
  ID2D1Geometry* Geometry() {
    Finish();
    return geo_.Get();
  }
  void Fill(uint32_t rgb, float a) {
    Finish();
    g_.Rt()->FillGeometry(geo_.Get(), g_.Brush(rgb, a));
  }

 private:
  void Finish() {
    if (sink_) {
      sink_->Close();
      sink_.Reset();
    }
  }
  Gfx& g_;
  ComPtr<ID2D1PathGeometry> geo_;
  ComPtr<ID2D1GeometrySink> sink_;
};
}  // namespace

// Pebble's own mark, the same drawing as its icon (tools/make-icon.py): one folded ribbon makes a P,
// and the dot in its bowl is the one thing to do now. s is its height.
void DrawMark(Gfx& g, float cx, float cy, float s) {
  ID2D1RenderTarget* rt = g.Rt();
  const float u = s / 228.f;  // the icon's units
  const float l = cx - 98 * u, t = cy - 114 * u, r = cx + 98 * u, b = cy + 114 * u;
  const float R0 = 84 * u, fold = t + 168 * u, tail = 86 * u, foot = tail / 2, rad = 44 * u, bx = r - R0, by = t + R0;
  auto fill = [&](ID2D1Geometry* geo, uint32_t c0, uint32_t c1, uint32_t c2, D2D1_POINT_2F from, D2D1_POINT_2F to) {
    const D2D1_GRADIENT_STOP stops[] = {{0.f, Rgb(c0)}, {0.45f, Rgb(c1)}, {1.f, Rgb(c2)}};
    ComPtr<ID2D1GradientStopCollection> coll;
    ComPtr<ID2D1LinearGradientBrush> grad;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 3, &coll)) &&
        SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), coll.Get(), &grad)))
      rt->FillGeometry(geo, grad.Get());
  };
  Path under(g);
  under.Begin(l, fold - u, true).To(l + tail, fold - u).To(l + tail, b - foot).Arc(l, b - foot, foot, true, false).End(true);
  fill(under.Geometry(), 0xA01C49, 0xC92C54, 0xDC3A5B, {l, fold}, {l, b});
  Path bowl(g);
  bowl.Begin(l + rad, t, true).To(bx, t).Arc(bx, fold, R0, true, false).To(l, fold).To(l, t + rad).Arc(l + rad, t, rad, true, false).End(true);
  fill(bowl.Geometry(), 0xFFC48A, 0xFF8258, 0xF9423F, {l + 8 * u, t}, {r - 8 * u, fold});
  g.FillCircle(bx, by, 33 * u, 0xFFFAF6, 1.f);
}

void IconMic(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w) {
  const float bw = s * 0.34f, top = cy - s * 0.46f, bot = cy + s * 0.08f;
  g.StrokeRR(R(cx - bw / 2, top, cx + bw / 2, bot), bw / 2, rgb, a, w);
  Path p(g);
  p.Begin(cx - s * 0.3f, cy - s * 0.08f)
      .Curve(cx - s * 0.3f, cy + s * 0.3f, cx + s * 0.3f, cy + s * 0.3f, cx + s * 0.3f, cy - s * 0.08f)
      .End();
  p.Stroke(rgb, a, w);
  g.Line(cx, cy + s * 0.25f, cx, cy + s * 0.44f, rgb, a, w);
}

void IconClock(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w) {
  g.StrokeCircle(cx, cy, s * 0.44f, rgb, a, w);
  g.Line(cx, cy, cx, cy - s * 0.24f, rgb, a, w);
  g.Line(cx, cy, cx + s * 0.17f, cy + s * 0.1f, rgb, a, w);
}

void IconPin(Gfx& g, float cx, float cy, float s, uint32_t rgb, bool filled, float w) {
  ID2D1RenderTarget* rt = g.Rt();
  D2D1_MATRIX_3X2_F old;
  rt->GetTransform(&old);
  rt->SetTransform(D2D1::Matrix3x2F::Rotation(40.f, D2D1::Point2F(cx, cy)) * old);
  Path body(g);
  body.Begin(cx - s * 0.13f, cy - s * 0.38f, true)
      .To(cx - s * 0.13f, cy - s * 0.08f)
      .To(cx - s * 0.28f, cy + s * 0.1f)
      .To(cx + s * 0.28f, cy + s * 0.1f)
      .To(cx + s * 0.13f, cy - s * 0.08f)
      .To(cx + s * 0.13f, cy - s * 0.38f)
      .End(true);
  if (filled) body.Fill(rgb, 1.f);
  else body.Stroke(rgb, 1.f, w);
  g.Line(cx - s * 0.22f, cy - s * 0.42f, cx + s * 0.22f, cy - s * 0.42f, rgb, 1.f, w);
  g.Line(cx, cy + s * 0.1f, cx, cy + s * 0.46f, rgb, 1.f, w);
  rt->SetTransform(old);
}

void IconMinus(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w) {
  g.Line(cx - s * 0.42f, cy, cx + s * 0.42f, cy, rgb, a, w);
}

void IconPlus(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w) {
  g.Line(cx - s * 0.45f, cy, cx + s * 0.45f, cy, rgb, a, w);
  g.Line(cx, cy - s * 0.45f, cx, cy + s * 0.45f, rgb, a, w);
}

void IconCheck(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w) {
  Path p(g);
  p.Begin(cx - s * 0.36f, cy + s * 0.0f).To(cx - s * 0.1f, cy + s * 0.26f).To(cx + s * 0.38f, cy - s * 0.26f).End();
  p.Stroke(rgb, a, w);
}

void IconChevron(Gfx& g, float cx, float cy, float s, bool down, uint32_t rgb, float a, float w) {
  Path p(g);
  if (down) p.Begin(cx - s * 0.32f, cy - s * 0.16f).To(cx, cy + s * 0.16f).To(cx + s * 0.32f, cy - s * 0.16f).End();
  else p.Begin(cx - s * 0.16f, cy - s * 0.32f).To(cx + s * 0.16f, cy).To(cx - s * 0.16f, cy + s * 0.32f).End();
  p.Stroke(rgb, a, w);
}

// A solid triangle pointing right, with softened corners.
void IconPlay(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a) {
  Path p(g);
  p.Begin(cx - s * 0.36f, cy - s * 0.46f, true).To(cx + s * 0.46f, cy).To(cx - s * 0.36f, cy + s * 0.46f).End(true);
  p.Fill(rgb, a);
  p.Stroke(rgb, a, s * 0.16f);
}

// Lines of text with a cursor at the end of the last one.
void IconText(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w) {
  const float l = cx - s * 0.42f, r = cx + s * 0.42f;
  g.Line(l, cy - s * 0.32f, r, cy - s * 0.32f, rgb, a, w);
  g.Line(l, cy, cx + s * 0.1f, cy, rgb, a, w);
  g.Line(l, cy + s * 0.32f, cx - s * 0.02f, cy + s * 0.32f, rgb, a, w);
  g.Line(cx + s * 0.32f, cy - s * 0.04f, cx + s * 0.32f, cy + s * 0.38f, rgb, a, w);
}

void IconX(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w) {
  g.Line(cx - s * 0.3f, cy - s * 0.3f, cx + s * 0.3f, cy + s * 0.3f, rgb, a, w);
  g.Line(cx + s * 0.3f, cy - s * 0.3f, cx - s * 0.3f, cy + s * 0.3f, rgb, a, w);
}

void IconRepeat(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w) {
  // A flat loop in two halves, each ending in an arrowhead.
  const float hw = s * 0.42f, hh = s * 0.28f, r = s * 0.2f, h = s * 0.17f;
  for (const float d : {1.f, -1.f}) {
    Path p(g);
    p.Begin(cx - d * hw, cy + d * s * 0.02f).To(cx - d * hw, cy - d * (hh - r))
        .Arc(cx - d * (hw - r), cy - d * hh, r, true, false).To(cx + d * hw, cy - d * hh).End();
    p.Stroke(rgb, a, w);
    g.Line(cx + d * hw, cy - d * hh, cx + d * (hw - h), cy - d * (hh + h), rgb, a, w);
    g.Line(cx + d * hw, cy - d * hh, cx + d * (hw - h), cy - d * (hh - h), rgb, a, w);
  }
}

void IconRetry(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a, float w) {
  const float r = s * 0.38f;
  const float a0 = -kPi * 0.3f, a1 = a0 + kPi * 1.65f;
  Path p(g);
  p.Begin(cx + r * std::cos(a0), cy + r * std::sin(a0)).Arc(cx + r * std::cos(a1), cy + r * std::sin(a1), r, true, true).End();
  p.Stroke(rgb, a, w);
  // Arrowhead at the end of the sweep, pointing along the clockwise tangent.
  const float hx = cx + r * std::cos(a1), hy = cy + r * std::sin(a1);
  const float tx = -std::sin(a1), ty = std::cos(a1), nx = std::cos(a1), ny = std::sin(a1);
  const float L = s * 0.2f;
  g.Line(hx, hy, hx - tx * L + nx * L * 0.8f, hy - ty * L + ny * L * 0.8f, rgb, a, w);
  g.Line(hx, hy, hx - tx * L - nx * L * 0.8f, hy - ty * L - ny * L * 0.8f, rgb, a, w);
}

void ProgressRing(Gfx& g, float cx, float cy, float r, float f, uint32_t rgb, float w) {
  g.StrokeCircle(cx, cy, r, 0xFFFFFF, 0.16f, w);
  if (f <= 0.f) return;
  if (f >= 0.999f) {
    g.StrokeCircle(cx, cy, r, rgb, 1.f, w);
    return;
  }
  const float end = -kPi / 2 + f * 2 * kPi;
  Path p(g);
  p.Begin(cx, cy - r).Arc(cx + r * std::cos(end), cy + r * std::sin(end), r, true, f > 0.5f).End();
  p.Stroke(rgb, 1.f, w);
}

void ArcRing(Gfx& g, float cx, float cy, float r, float f, float w, float a) {
  g.StrokeCircle(cx, cy, r, 0xFFFFFF, 0.09f * a, w);
  if (f <= 0.002f || a < 0.01f) return;
  auto arc = [&](uint32_t rgb, float alpha, float width) {
    if (f >= 0.999f) {
      g.StrokeCircle(cx, cy, r, rgb, alpha, width);
      return;
    }
    const float end = -kPi / 2 + f * 2 * kPi;
    Path p(g);
    p.Begin(cx, cy - r).Arc(cx + r * std::cos(end), cy + r * std::sin(end), r, true, f > 0.5f).End();
    p.Stroke(rgb, alpha, width);
  };
  arc(theme::Cyan, 0.16f * a, w * 2.4f);  // glow
  arc(theme::CyanDeep, 0.9f * a, w);
  arc(theme::Cyan, a, w * 0.62f);         // bright core
}

namespace {
uint32_t Mix(uint32_t a, uint32_t b, float t) {
  t = std::clamp(t, 0.f, 1.f);
  auto ch = [&](int sh) {
    const float x = ((a >> sh) & 0xFF) * (1 - t) + ((b >> sh) & 0xFF) * t;
    return static_cast<uint32_t>(std::lround(x)) << sh;
  };
  return ch(16) | ch(8) | ch(0);
}
// The sweep's colour at a point 0..1 round the ring: cyan at the top, through blue, to violet.
uint32_t SweepColor(float t) {
  return t < 0.5f ? Mix(theme::Cyan, 0x7FA8FF, t * 2) : Mix(0x7FA8FF, theme::Accent, (t - 0.5f) * 2);
}
void StrokeArc(Gfx& g, float cx, float cy, float r, float a0, float a1, uint32_t rgb, float alpha, float w) {
  if (a1 - a0 < 0.0005f) return;
  if (a1 - a0 >= 2 * kPi - 0.001f) {
    g.StrokeCircle(cx, cy, r, rgb, alpha, w);
    return;
  }
  Path p(g);
  p.Begin(cx + r * std::cos(a0), cy + r * std::sin(a0))
      .Arc(cx + r * std::cos(a1), cy + r * std::sin(a1), r, true, a1 - a0 > kPi)
      .End();
  p.Stroke(rgb, alpha, w);
}
}  // namespace

void ProgressRing(Gfx& g, float cx, float cy, float r, float w, float f, int n, float a, float lift, float full) {
  if (a < 0.01f) return;
  f = std::clamp(f, 0.f, 1.f);
  const bool seg = n >= 2 && n <= 16;
  const int segs = seg ? n : 1;
  const float span = 2 * kPi / segs, top = -kPi / 2;
  // Gap between segments, counting the round caps, so the visible gap is the same at any size.
  const float gap = seg ? (w + std::max(2.4f, w * 0.55f)) / r : 0.f;

  // All done: a faint halo just outside the ring.
  if (full > 0.01f) {
    g.StrokeCircle(cx, cy, r + w * 1.25f, theme::Accent, 0.10f * full * a, w * 1.6f);
    g.StrokeCircle(cx, cy, r + w * 1.25f, theme::Cyan, 0.22f * full * a, 0.9f);
  }
  for (int i = 0; i < segs; ++i) {
    const float a0 = top + i * span + gap / 2, a1 = top + (i + 1) * span - gap / 2;
    StrokeArc(g, cx, cy, r, a0, a1, 0xFFFFFF, (0.13f + 0.06f * lift) * a, w);
    const float u = std::clamp(f * segs - i, 0.f, 1.f);
    if (u <= 0.001f) continue;
    const float e = a0 + (a1 - a0) * u;
    if (seg) {
      const uint32_t col = SweepColor((i + 0.5f * u) / segs);
      StrokeArc(g, cx, cy, r, a0, e, col, 0.16f * a, w * 2.5f);  // glow
      StrokeArc(g, cx, cy, r, a0, e, col, a, w);
      if (u < 0.985f) {  // filling: a bright tip leads
        g.FillCircle(cx + r * std::cos(e), cy + r * std::sin(e), w * 0.95f, col, 0.35f * a);
        g.FillCircle(cx + r * std::cos(e), cy + r * std::sin(e), w * 0.42f, 0xFFFFFF, 0.95f * a);
      }
    } else {
      // Continuous ring: one soft glow, then short steps so the colour sweeps smoothly.
      StrokeArc(g, cx, cy, r, a0, e, SweepColor(f * 0.5f), 0.14f * a, w * 2.5f);
      const int steps = std::max(1, static_cast<int>(std::ceil((e - a0) / 0.14f)));
      for (int k = 0; k < steps; ++k) {
        const float s0 = a0 + (e - a0) * k / steps, s1 = a0 + (e - a0) * (k + 1) / steps;
        StrokeArc(g, cx, cy, r, s0, s1, SweepColor((s0 - top + s1 - top) / 2 / (2 * kPi)), a, w);
      }
      if (f < 0.995f) g.FillCircle(cx + r * std::cos(e), cy + r * std::sin(e), w * 0.42f, 0xFFFFFF, 0.9f * a);
    }
  }
}

void RingDisc(Gfx& g, float cx, float cy, float r, float a, float lift) {
  if (a < 0.01f) return;
  g.FillCircle(cx, cy, r, theme::Disc, a);
  g.FillCircle(cx, cy - r * 0.32f, r * 0.66f, 0xFFFFFF, (0.022f + 0.012f * lift) * a);  // dome sheen
  g.StrokeCircle(cx, cy, r - 0.5f, 0xFFFFFF, (0.07f + 0.05f * lift) * a, 1.f);
  // The upper rim catches the light; it fades out toward the sides.
  for (int i = 0; i < 6; ++i) {
    const float spread = 0.35f + i * 0.17f;
    StrokeArc(g, cx, cy, r - 0.5f, -kPi / 2 - spread, -kPi / 2 + spread, 0xFFFFFF, (0.035f + 0.01f * lift) * a, 1.f);
  }
  g.StrokeCircle(cx, cy, r - 3.f, 0x000000, 0.25f * a, 1.f);  // inner groove
}

void IconWave(Gfx& g, float cx, float cy, float s, uint32_t rgb, float a) {
  const float hs[] = {0.32f, 0.62f, 1.f, 0.62f, 0.32f};
  const float step = s * 0.2f, w = std::max(1.6f, s * 0.11f);
  for (int i = 0; i < 5; ++i) {
    const float x = cx + (i - 2) * step, h = s * 0.5f * hs[i];
    g.Line(x, cy - h, x, cy + h, rgb, a, w);
  }
}

void Spinner(Gfx& g, float cx, float cy, float r, float phase, uint32_t rgb, float w, float a) {
  g.StrokeCircle(cx, cy, r, 0xFFFFFF, 0.14f * a, w);
  const float start = phase * 2 * kPi - kPi / 2, sweep = 0.28f * 2 * kPi;
  Path p(g);
  p.Begin(cx + r * std::cos(start), cy + r * std::sin(start))
      .Arc(cx + r * std::cos(start + sweep), cy + r * std::sin(start + sweep), r, true, false)
      .End();
  p.Stroke(rgb, a, w);
}

// Optical sizes, as fractions of the shared box (tuned by eye at real size, side by side): the
// starburst's thin rays carry little weight, so it is the largest; the cloud is dense and bright, so
// it sits smaller; so does Pebble's own solid mark, which is drawn rather than loaded.
void DrawIdentity(Gfx& g, Identity id, float cx, float cy, float box, float a) {
  if (a <= 0.005f) return;
  if (id != Identity::Pebble) {
    const bool claude = id == Identity::Claude;
    const float h = box * (claude ? 0.46f : 0.415f);
    if (g.Image(claude ? IDR_ENGINE_CLAUDE : IDR_ENGINE_CODEX, R(cx - h, cy - h, cx + h, cy + h), a)) return;
  }
  if (a < 0.999f) g.PushLayer(R(cx - box, cy - box, cx + box, cy + box), a);
  DrawMark(g, cx, cy, box * 0.84f);
  if (a < 0.999f) g.PopLayer();
}

}  // namespace pebble
