#include "screen_display_name.h"

#include "language_text.h"

#include <QGuiApplication>
#include <QRect>
#include <QScreen>

#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace vtrpon {
namespace {

struct MonitorName {
  QString friendly;   // EDID monitor name, may be empty
  bool internal = false;
  bool found = false;
};

// The monitor behind a GDI device name (such as \\.\DISPLAY1) from the Windows
// display configuration.
MonitorName monitorForGdiName(const QString &gdiName) {
  MonitorName result;
  UINT32 pathCount = 0, modeCount = 0;
  if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS)
    return result;
  std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
  std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
  if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr)
      != ERROR_SUCCESS)
    return result;
  for (UINT32 i = 0; i < pathCount; ++i) {
    const DISPLAYCONFIG_PATH_INFO &path = paths[i];
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
    source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    source.header.size = sizeof(source);
    source.header.adapterId = path.sourceInfo.adapterId;
    source.header.id = path.sourceInfo.id;
    if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) continue;
    if (QString::fromWCharArray(source.viewGdiDeviceName).compare(gdiName, Qt::CaseInsensitive) != 0) continue;
    DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
    target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
    target.header.size = sizeof(target);
    target.header.adapterId = path.targetInfo.adapterId;
    target.header.id = path.targetInfo.id;
    if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS)
      result.friendly = QString::fromWCharArray(target.monitorFriendlyDeviceName).trimmed();
    const auto tech = path.targetInfo.outputTechnology;
    result.internal = tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL
        || tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED
        || tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED;
    result.found = true;
    return result;
  }
  return result;
}

} // namespace

QString screenDisplayLabel(const QScreen *screen) {
  if (!screen) return {};
  const auto screens = QGuiApplication::screens();
  const int number = int(screens.indexOf(const_cast<QScreen *>(screen))) + 1;
  QString name = screen->name();
  if (name.isEmpty() || name.startsWith(QLatin1String("\\\\.\\"))) {
    const MonitorName monitor = monitorForGdiName(name);
    if (!monitor.friendly.isEmpty()) name = monitor.friendly;
    else if (monitor.internal) name = uiText("display.builtin");
    else if (const QString model = screen->model().trimmed();
             !model.isEmpty() && !model.startsWith(QLatin1Char('\\')))
      name = model;
    else name = uiText("display.numbered").arg(number);
  }
  // Pixels of the display (Qt's geometry is scaled by the Windows scale).
  const QRect g = screen->geometry();
  const qreal ratio = screen->devicePixelRatio();
  QString label = QStringLiteral("%1: %2 (%3x%4)").arg(number).arg(name)
      .arg(qRound(g.width() * ratio)).arg(qRound(g.height() * ratio));
  if (screen == QGuiApplication::primaryScreen()) label += QLatin1Char(' ') + uiText("display.main_marker");
  return label;
}

} // namespace vtrpon
