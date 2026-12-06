#include "power_resume_monitor.h"

#include <QCoreApplication>
#include <QDebug>
#include <QGuiApplication>
#include <QScreen>
#include <QStringList>
#include <QWidget>

#include <windows.h>

namespace vtrpon {
namespace {
// Time spent suspended that counts as a sleep / hibernation.
constexpr unsigned long long kSuspendGapMs = 4000;
// One resume produces several messages (automatic + suspend, both sources).
constexpr qint64 kDuplicateWindowMs = 60000;
// Quiet time after the last display notification before comparing.
constexpr int kDisplaySettleMs = 2000;
} // namespace

PowerResumeMonitor::PowerResumeMonitor(QWidget *window, QObject *parent)
    : QObject(parent) {
  QCoreApplication::instance()->installNativeEventFilter(this);
  if (window) {
    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    notification_ = RegisterSuspendResumeNotification(hwnd, DEVICE_NOTIFY_WINDOW_HANDLE);
  }
  lastTickMs_ = GetTickCount64();
  ULONGLONG unbiased = 0;
  if (QueryUnbiasedInterruptTime(&unbiased)) lastUnbiased100ns_ = unbiased;
  gapTimer_.setInterval(2000);
  connect(&gapTimer_, &QTimer::timeout, this, &PowerResumeMonitor::checkSuspendGap);
  gapTimer_.start();
  displaySignature_ = displaySignature();
  displaySettle_.setSingleShot(true);
  displaySettle_.setInterval(kDisplaySettleMs);
  connect(&displaySettle_, &QTimer::timeout, this, &PowerResumeMonitor::checkDisplays);
  const auto watchScreen = [this](QScreen *screen) {
    if (!screen) return;
    connect(screen, &QScreen::geometryChanged, this, &PowerResumeMonitor::scheduleDisplayCheck);
    connect(screen, &QScreen::logicalDotsPerInchChanged, this,
            &PowerResumeMonitor::scheduleDisplayCheck);
    connect(screen, &QScreen::refreshRateChanged, this,
            &PowerResumeMonitor::scheduleDisplayCheck);
  };
  for (QScreen *screen : QGuiApplication::screens()) watchScreen(screen);
  connect(qApp, &QGuiApplication::screenAdded, this, [this, watchScreen](QScreen *screen) {
    watchScreen(screen);
    scheduleDisplayCheck();
  });
  connect(qApp, &QGuiApplication::screenRemoved, this,
          &PowerResumeMonitor::scheduleDisplayCheck);
}

QString PowerResumeMonitor::displaySignature() {
  QStringList lines;
  for (const QScreen *screen : QGuiApplication::screens()) {
    const QRect g = screen->geometry();
    const QSize pixels = (QSizeF(g.size()) * screen->devicePixelRatio()).toSize();
    lines << QStringLiteral("%1 %2x%3 (%4x%5 at %6,%7) %8Hz")
                 .arg(screen->name())
                 .arg(pixels.width()).arg(pixels.height())
                 .arg(g.width()).arg(g.height()).arg(g.x()).arg(g.y())
                 .arg(qRound(screen->refreshRate()));
  }
  lines.sort();
  return lines.join(QLatin1Char('\n'));
}

void PowerResumeMonitor::scheduleDisplayCheck() { displaySettle_.start(); }

void PowerResumeMonitor::checkDisplays() {
  const QString now = displaySignature();
  if (now == displaySignature_) return;  // changed and changed back
  qInfo().noquote() << "DISPLAY configuration changed\n  before:" << displaySignature_
                    << "\n  after:" << now;
  displaySignature_ = now;
  // Waking from sleep reconnects the displays; that is the resume banner's.
  if (sinceReport_.isValid() && sinceReport_.elapsed() < kDuplicateWindowMs) return;
  emit displayChanged(now);
}

PowerResumeMonitor::~PowerResumeMonitor() {
  if (auto *app = QCoreApplication::instance()) app->removeNativeEventFilter(this);
  if (notification_)
    UnregisterSuspendResumeNotification(static_cast<HPOWERNOTIFY>(notification_));
}

bool PowerResumeMonitor::nativeEventFilter(const QByteArray &eventType, void *message,
                                           qintptr *) {
  if (eventType != "windows_generic_MSG" || !message) return false;
  const auto *msg = static_cast<const MSG *>(message);
  if (msg->message == WM_DISPLAYCHANGE) {
    QMetaObject::invokeMethod(this, [this] { scheduleDisplayCheck(); }, Qt::QueuedConnection);
    return false;
  }
  if (msg->message != WM_POWERBROADCAST) return false;
  switch (msg->wParam) {
  case PBT_APMSUSPEND:
    qInfo() << "POWER suspend";
    break;
  case PBT_APMRESUMEAUTOMATIC:
  case PBT_APMRESUMESUSPEND:
    // Queued: Windows sends this synchronously during the power transition.
    QMetaObject::invokeMethod(this, [this] { report(QStringLiteral("power-broadcast")); },
                              Qt::QueuedConnection);
    break;
  default:
    break;
  }
  return false;
}

void PowerResumeMonitor::checkSuspendGap() {
  const unsigned long long tick = GetTickCount64();
  ULONGLONG unbiased = 0;
  if (!QueryUnbiasedInterruptTime(&unbiased)) return;
  const unsigned long long tickDelta = tick - lastTickMs_;
  const unsigned long long runningDelta = (unbiased - lastUnbiased100ns_) / 10000;
  lastTickMs_ = tick;
  lastUnbiased100ns_ = unbiased;
  if (tickDelta > runningDelta + kSuspendGapMs) {
    qInfo() << "POWER suspended for about" << (tickDelta - runningDelta) / 1000 << "s";
    report(QStringLiteral("suspend-gap"));
  }
}


void PowerResumeMonitor::report(const QString &source) {
  if (sinceReport_.isValid() && sinceReport_.elapsed() < kDuplicateWindowMs) return;
  sinceReport_.start();
  qInfo().noquote() << "POWER resume detected:" << source;
  emit resumed(source);
}

} // namespace vtrpon
