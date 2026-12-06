// Four-corner keystone homography (output -> source).
#include "keystone.h"

#include <cmath>
#include <cstdio>

namespace {
int failures = 0;
void check(bool condition, const char *what, int line) {
  if (!condition) {
    std::fprintf(stderr, "keystone check failed line %d: %s\n", line, what);
    ++failures;
  }
}
#define CHECK(x) check((x), #x, __LINE__)
bool near(const QPointF &a, const QPointF &b) {
  return std::abs(a.x() - b.x()) < 1e-4 && std::abs(a.y() - b.y()) < 1e-4;
}
} // namespace

int main() {
  using namespace vtrpon;
  const KeystoneCorners identity;
  CHECK(identity.isIdentity());
  const auto i = keystoneOutputToSource(identity);
  CHECK(near(keystoneApply(i, {0.3, 0.7}), {0.3, 0.7}));

  // Each pinned corner of the output must sample the matching source corner.
  KeystoneCorners c;
  c.topLeft = {0.10, 0.05};
  c.topRight = {0.92, 0.00};
  c.bottomRight = {1.00, 0.97};
  c.bottomLeft = {0.02, 0.90};
  const auto h = keystoneOutputToSource(c);
  CHECK(near(keystoneApply(h, c.topLeft), {0, 0}));
  CHECK(near(keystoneApply(h, c.topRight), {1, 0}));
  CHECK(near(keystoneApply(h, c.bottomRight), {1, 1}));
  CHECK(near(keystoneApply(h, c.bottomLeft), {0, 1}));
  // A point outside the quad maps outside 0..1 (drawn black).
  const QPointF outside = keystoneApply(h, {0.0, 0.0});
  CHECK(outside.x() < 0.0 || outside.y() < 0.0);

  // Plain scaling (no perspective) also works.
  KeystoneCorners scaled;
  scaled.topLeft = {0.25, 0.25};
  scaled.topRight = {0.75, 0.25};
  scaled.bottomRight = {0.75, 0.75};
  scaled.bottomLeft = {0.25, 0.75};
  CHECK(near(keystoneApply(keystoneOutputToSource(scaled), {0.5, 0.5}), {0.5, 0.5}));
  CHECK(near(keystoneApply(keystoneOutputToSource(scaled), {0.25, 0.25}), {0, 0}));

  // Text round trip; invalid text falls back to identity.
  CHECK(keystoneFromText(keystoneToText(c)) == c);
  CHECK(keystoneFromText(QStringLiteral("1,2,3")).isIdentity());

  if (failures == 0) std::printf("keystone: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
