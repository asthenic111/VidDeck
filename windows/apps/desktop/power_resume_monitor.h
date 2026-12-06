#pragma once

#include <QAbstractNativeEventFilter>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

class QWidget;

namespace vtrpon {

// VidDeck 1.11: reports when Windows resumes from sleep (S3 / Modern
// Standby) or hibernation (S4). Decoders and WASAPI devices do not recover
// reliably after that, so the Controller offers a restart.
//
// Two independent sources:
//  - WM_POWERBROADCAST resume messages (also registered with
//    RegisterSuspendResumeNotification for Modern Standby);
//  - the gap between GetTickCount64 (includes suspended time) and
//    QueryUnbiasedInterruptTime (excludes it). A busy or frozen GUI thread
//    moves both clocks equally, so it never triggers this.
class PowerResumeMonitor final : public QObject, public QAbstractNativeEventFilter {
  Q_OBJECT

public:
  explicit PowerResumeMonitor(QWidget *window, QObject *parent = nullptr);
  ~PowerResumeMonitor() override;

  bool nativeEventFilter(const QByteArray &eventType, void *message,
                         qintptr *result) override;

  // VidDeck 1.23.1: one line per screen (name, geometry, scale, refresh
  // rate), sorted. Public for tests.
  static QString displaySignature();

signals:
  void resumed(const QString &source);
  // A display was connected or removed, or a resolution / scale / refresh
  // rate changed (for example an HDMI cable was unplugged). Video outputs
  // and decoders do not recover reliably, so a restart is offered as after
  // a resume. Not emitted for a change that belongs to a recent resume.
  void displayChanged(const QString &detail);

private:
  void report(const QString &source);
  void checkSuspendGap();
  void scheduleDisplayCheck();
  void checkDisplays();

  QTimer gapTimer_;
  // Windows changes the configuration in several steps; compare once it
  // has settled.
  QTimer displaySettle_;
  QString displaySignature_;
  unsigned long long lastTickMs_ = 0;
  unsigned long long lastUnbiased100ns_ = 0;
  QElapsedTimer sinceReport_;
  void *notification_ = nullptr;
};

} // namespace vtrpon
