#pragma once

#include <QString>
#include <QVector>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>

// VidDeck: audio waveform strip for the EDIT panel. The peaks are decoded
// in a background GStreamer pipeline (mono, 8 kHz, one peak per 256 samples
// = 32 ms) and drawn under the seek position with the IN/OUT range.
class AudioWaveformWidget final : public QWidget {
  Q_OBJECT
public:
  explicit AudioWaveformWidget(QWidget *parent = nullptr);
  ~AudioWaveformWidget() override;

  void setSource(const QString &absolutePath);
  void clearSource();
  void setDuration(qint64 durationMs);
  void setPosition(qint64 positionMs);
  void setRange(qint64 inPointMs, qint64 outPointMs);
  void clearRange();

  static constexpr int kSampleRate = 8000;
  static constexpr int kSamplesPerPeak = 256;

  // VidDeck 1.23.1: decode workers are detached and never joined on the GUI
  // thread. Number of workers still running (cancelled ones included).
  static int activeWorkerCount();
  // Test hook: runs on the worker thread before the file is opened.
  static void setWorkerStartHookForTesting(std::function<void(const QString &)> hook);

signals:
  void seekRequested(qint64 positionMs);

protected:
  void paintEvent(QPaintEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;

private:
  void stopWorker();
  void appendPeaks(quint64 generation, const QVector<float> &peaks, bool finished);
  qint64 timeAt(int x) const;
  int xAt(qint64 timeMs) const;

  QString source_;
  QVector<float> peaks_;
  bool finished_ = false;
  qint64 durationMs_ = -1;
  qint64 positionMs_ = 0;
  qint64 inPointMs_ = -1;
  qint64 outPointMs_ = -1;
  quint64 generation_ = 0;
  std::shared_ptr<std::atomic_bool> cancel_;
};
