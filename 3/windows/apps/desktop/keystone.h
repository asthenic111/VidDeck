#pragma once

#include <QPointF>
#include <QString>

#include <array>

namespace vtrpon {

// Four-corner pin: where the picture's corners land on the output, in
// normalized output coordinates (0..1, origin top-left).
struct KeystoneCorners {
  QPointF topLeft{0.0, 0.0};
  QPointF topRight{1.0, 0.0};
  QPointF bottomRight{1.0, 1.0};
  QPointF bottomLeft{0.0, 1.0};
  bool operator==(const KeystoneCorners &) const = default;
  bool isIdentity() const;
};

// Row-major 3x3 homography mapping OUTPUT coordinates to SOURCE texture
// coordinates (both normalized, top-left origin):
//   [sx, sy, w] = H * [ox, oy, 1],  source = (sx / w, sy / w)
// Outside 0..1 the output is black. Returns identity for degenerate corners.
std::array<float, 9> keystoneOutputToSource(const KeystoneCorners &corners);
// Maps one output point to the source (test helper).
QPointF keystoneApply(const std::array<float, 9> &h, const QPointF &output);

QString keystoneToText(const KeystoneCorners &corners);
KeystoneCorners keystoneFromText(const QString &text);

// GLSL fragment shader for GStreamer glshader (uniforms h00..h22, hatch:
// 1 = crosshatch test pattern instead of the picture).
const char *keystoneGlslFragment();

} // namespace vtrpon
