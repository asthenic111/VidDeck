#pragma once

#include <QSize>
#include <QSizeF>
#include <QString>

namespace vtrpon {

// Both sizes are Qt logical pixels (already adjusted for the OS display scale).
// Call before constructing the Controller to establish the display density.
// VidDeck 1.23.0: by default the Controller follows the Windows display
// scale only (a larger monitor shows more), and is reduced only when it does
// not fit. scaleWithResolution restores the former behaviour: enlarge with
// the resolution so the Controller looks like 1920x1080 on every monitor.
qreal controllerScaleForGeometry(const QSizeF &screenSize,
                                 const QSizeF &availableSize,
                                 bool scaleWithResolution = false);
// Settings key of that choice (bool, default false). Applied at start-up.
inline constexpr const char *kControllerScaleWithResolutionKey =
    "appearance/controllerScaleWithResolution";
void setUiScale(qreal scale);
qreal uiScale();
int scalePx(int value);
void setUiTextSize(int size);
int uiTextSize();
qreal uiTextScale();
int scaleTextPx(int value);
QSize scaleSize(int width, int height);
QString scaledStyleSheet(const QString &styleSheet);
QString scaledStyleSheet(const QString &styleSheet, qreal scale);

} // namespace vtrpon
