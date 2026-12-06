#include "keystone.h"

#include <QStringList>

#include <cmath>

namespace vtrpon {
namespace {

using Mat3 = std::array<double, 9>;

// Square (0,0),(1,0),(1,1),(0,1) -> quad p0..p3 (Heckbert's projective map).
bool squareToQuad(const QPointF p[4], Mat3 &m) {
  const double x0 = p[0].x(), y0 = p[0].y(), x1 = p[1].x(), y1 = p[1].y();
  const double x2 = p[2].x(), y2 = p[2].y(), x3 = p[3].x(), y3 = p[3].y();
  const double sx = x0 - x1 + x2 - x3;
  const double sy = y0 - y1 + y2 - y3;
  double a, b, c, d, e, f, g, h;
  if (std::abs(sx) < 1e-12 && std::abs(sy) < 1e-12) {
    a = x1 - x0; b = x2 - x1; c = x0;
    d = y1 - y0; e = y2 - y1; f = y0;
    g = 0.0; h = 0.0;
  } else {
    const double dx1 = x1 - x2, dx2 = x3 - x2, dy1 = y1 - y2, dy2 = y3 - y2;
    const double det = dx1 * dy2 - dx2 * dy1;
    if (std::abs(det) < 1e-12) return false;
    g = (sx * dy2 - dx2 * sy) / det;
    h = (dx1 * sy - sx * dy1) / det;
    a = x1 - x0 + g * x1; b = x3 - x0 + h * x3; c = x0;
    d = y1 - y0 + g * y1; e = y3 - y0 + h * y3; f = y0;
  }
  // [x, y, w] = M * [u, v, 1]
  m = {a, b, c, d, e, f, g, h, 1.0};
  return true;
}

bool invert(const Mat3 &m, Mat3 &out) {
  const double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6])
                   + m[2] * (m[3] * m[7] - m[4] * m[6]);
  if (std::abs(det) < 1e-12) return false;
  const double inv = 1.0 / det;
  out = {(m[4] * m[8] - m[5] * m[7]) * inv, (m[2] * m[7] - m[1] * m[8]) * inv,
         (m[1] * m[5] - m[2] * m[4]) * inv, (m[5] * m[6] - m[3] * m[8]) * inv,
         (m[0] * m[8] - m[2] * m[6]) * inv, (m[2] * m[3] - m[0] * m[5]) * inv,
         (m[3] * m[7] - m[4] * m[6]) * inv, (m[1] * m[6] - m[0] * m[7]) * inv,
         (m[0] * m[4] - m[1] * m[3]) * inv};
  return true;
}

constexpr std::array<float, 9> kIdentity{1, 0, 0, 0, 1, 0, 0, 0, 1};

} // namespace

bool KeystoneCorners::isIdentity() const { return *this == KeystoneCorners{}; }

std::array<float, 9> keystoneOutputToSource(const KeystoneCorners &corners) {
  if (corners.isIdentity()) return kIdentity;
  const QPointF quad[4] = {corners.topLeft, corners.topRight, corners.bottomRight, corners.bottomLeft};
  Mat3 forward{}, inverse{};
  if (!squareToQuad(quad, forward) || !invert(forward, inverse)) return kIdentity;
  std::array<float, 9> result{};
  for (int i = 0; i < 9; ++i) result[size_t(i)] = float(inverse[size_t(i)] / inverse[8]);
  return result;
}

QPointF keystoneApply(const std::array<float, 9> &h, const QPointF &output) {
  const double x = h[0] * output.x() + h[1] * output.y() + h[2];
  const double y = h[3] * output.x() + h[4] * output.y() + h[5];
  const double w = h[6] * output.x() + h[7] * output.y() + h[8];
  if (std::abs(w) < 1e-12) return {-1.0, -1.0};
  return {x / w, y / w};
}

QString keystoneToText(const KeystoneCorners &c) {
  QStringList values;
  for (const QPointF &p : {c.topLeft, c.topRight, c.bottomRight, c.bottomLeft})
    values << QString::number(p.x(), 'f', 4) << QString::number(p.y(), 'f', 4);
  return values.join(QLatin1Char(','));
}

KeystoneCorners keystoneFromText(const QString &text) {
  const QStringList values = text.split(QLatin1Char(','), Qt::SkipEmptyParts);
  KeystoneCorners corners;
  if (values.size() != 8) return corners;
  double v[8];
  for (int i = 0; i < 8; ++i) {
    bool ok = false;
    v[i] = values.at(i).toDouble(&ok);
    if (!ok || v[i] < -0.5 || v[i] > 1.5) return KeystoneCorners{};
  }
  corners.topLeft = {v[0], v[1]};
  corners.topRight = {v[2], v[3]};
  corners.bottomRight = {v[4], v[5]};
  corners.bottomLeft = {v[6], v[7]};
  return corners;
}

const char *keystoneGlslFragment() {
  return "#version 100\n"
         "#ifdef GL_ES\n"
         "precision highp float;\n"
         "#endif\n"
         "varying vec2 v_texcoord;\n"
         "uniform sampler2D tex;\n"
         "uniform float h00; uniform float h01; uniform float h02;\n"
         "uniform float h10; uniform float h11; uniform float h12;\n"
         "uniform float h20; uniform float h21; uniform float h22;\n"
         "uniform float hatch;\n"
         "uniform float blank;\n"
         "uniform float fade;\n"  // VidDeck 1.32.0: FTB, 0 = picture, 1 = black
         // Crosshatch test pattern in source space (keystone adjustment aid).
         "float crosshatch (vec2 uv) {\n"
         "  vec2 g = uv * vec2(16.0, 9.0);\n"
         "  vec2 f = abs(g - floor(g + 0.5));\n"
         "  float on = (f.x < 0.014 || f.y < 0.014) ? 1.0 : 0.0;\n"
         "  vec2 c = abs(uv - 0.5);\n"
         "  if (c.x < 0.0012 || c.y < 0.0021) on = 1.0;\n"
         "  float d = length((uv - 0.5) * vec2(16.0 / 9.0, 1.0));\n"
         "  if (abs(d - 0.45) < 0.0022 || abs(d - 0.15) < 0.0022) on = 1.0;\n"
         "  return on;\n"
         "}\n"
         "void main () {\n"
         "  float w = h20 * v_texcoord.x + h21 * v_texcoord.y + h22;\n"
         "  vec2 uv = vec2(h00 * v_texcoord.x + h01 * v_texcoord.y + h02,\n"
         "                 h10 * v_texcoord.x + h11 * v_texcoord.y + h12) / w;\n"
         "  if (blank > 0.5 || w <= 0.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0)\n"
         "    gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);\n"
         "  else if (hatch > 0.5)\n"
         "    gl_FragColor = vec4(vec3(crosshatch(uv)), 1.0);\n"
         "  else\n"
         "    gl_FragColor = texture2D(tex, uv);\n"
         "  gl_FragColor = vec4(gl_FragColor.rgb * (1.0 - clamp(fade, 0.0, 1.0)), 1.0);\n"
         "}\n";
}

} // namespace vtrpon
