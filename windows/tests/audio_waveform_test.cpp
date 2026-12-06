// VidDeck: the EDIT waveform decodes only the audio of a media file.
#include "audio_waveform_widget.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QImage>
#include <QPainter>
#include <QThread>

#include <gst/gst.h>

#include <atomic>
#include <cstdio>
#include <memory>

int main(int argc, char *argv[]) {
  gst_init(&argc, &argv);
  QApplication application(argc, argv);
  if (argc < 2) {
    std::fprintf(stderr, "usage: audio-waveform-test <media file>\n");
    return 2;
  }
  const QString original = QFileInfo(QString::fromLocal8Bit(argv[1])).absoluteFilePath();
  // Decode a copy under a Japanese folder name: user media often lives in
  // OneDrive folders such as "デスクトップ", which broke ANSI file names.
  QTemporaryDir temporary;
  const QString folder = temporary.filePath(QStringLiteral("素材フォルダー"));
  const QString path = folder + QStringLiteral("/波形テスト.mp4");
  if (!temporary.isValid() || !QDir().mkpath(folder) || !QFile::copy(original, path)) {
    std::fprintf(stderr, "FAIL: could not prepare the Japanese-path copy\n");
    return 1;
  }
  AudioWaveformWidget widget;
  widget.resize(600, 26);
  widget.setDuration(180000);
  widget.setSource(path);

  // The widget does not expose its peaks; probe completion by rendering.
  // A column counts when its peak reaches at least 3 px above the centre
  // line (about -29 dBFS), so silence or a missing audio stream fails.
  QElapsedTimer timer;
  timer.start();
  const auto litColumns = [](AudioWaveformWidget &target) {
    QImage image(target.size(), QImage::Format_ARGB32);
    target.render(&image);
    int columns = 0;
    const int probeRow = image.height() / 2 - 3;
    for (int x = 0; x < image.width(); ++x) {
      if (QColor(image.pixel(x, probeRow)).green() > 150) ++columns;
    }
    return columns;
  };
  const auto lit = [&] { return litColumns(widget); };
  int columns = 0;
  qint64 lastReport = 0;
  while (timer.elapsed() < 60000) {
    application.processEvents(QEventLoop::AllEvents, 50);
    columns = lit();
    if (timer.elapsed() - lastReport > 2000) {
      lastReport = timer.elapsed();
      std::fprintf(stderr, "progress: %d columns at %lld ms\n", columns,
                   static_cast<long long>(lastReport));
      std::fflush(stderr);
    }
    if (columns >= 580) break;
  }
  std::printf("waveform columns lit: %d / %d after %lld ms\n", columns,
              widget.width(), static_cast<long long>(timer.elapsed()));
  if (columns < 580) {
    std::fprintf(stderr, "FAIL: waveform did not cover the 180 s tone\n");
    return 1;
  }
  widget.clearSource();

  // VidDeck 1.23.1: switching files or closing EDIT must not wait for a
  // worker that is stuck opening a file (network drive, huge file); results
  // of the abandoned file must not reach the new one.
  auto gate = std::make_shared<std::atomic_bool>(false);
  auto entered = std::make_shared<std::atomic_int>(0);
  AudioWaveformWidget::setWorkerStartHookForTesting(
      [gate, entered, path](const QString &workerPath) {
        if (workerPath != path) return;
        ++*entered;
        QElapsedTimer stall;
        stall.start();
        while (!gate->load() && stall.elapsed() < 30000) QThread::msleep(2);
      });
  const QString missing = folder + QStringLiteral("/missing.mp4");
  AudioWaveformWidget switching;
  switching.resize(600, 26);
  switching.setDuration(180000);
  auto closing = std::make_unique<AudioWaveformWidget>();
  closing->resize(600, 26);
  closing->setDuration(180000);
  switching.setSource(path);
  closing->setSource(path);
  QElapsedTimer wait;
  wait.start();
  while (entered->load() < 2 && wait.elapsed() < 10000)
    application.processEvents(QEventLoop::AllEvents, 10);
  if (entered->load() < 2) {
    std::fprintf(stderr, "FAIL: the stalled workers did not start\n");
    return 1;
  }
  QElapsedTimer guiTime;
  guiTime.start();
  for (int repeat = 0; repeat < 20; ++repeat)
    switching.setSource(repeat % 2 ? path : missing);
  switching.setSource(missing);
  const qint64 switchMs = guiTime.elapsed();
  guiTime.restart();
  closing.reset();
  const qint64 closeMs = guiTime.elapsed();
  std::printf("switching 21 files with stalled workers: %lld ms, closing: %lld ms\n",
              static_cast<long long>(switchMs), static_cast<long long>(closeMs));
  if (switchMs > 500 || closeMs > 100) {
    std::fprintf(stderr, "FAIL: the GUI thread waited for a waveform worker\n");
    return 1;
  }
  gate->store(true);
  wait.restart();
  while (AudioWaveformWidget::activeWorkerCount() > 0 && wait.elapsed() < 30000)
    application.processEvents(QEventLoop::AllEvents, 20);
  for (int index = 0; index < 10; ++index)
    application.processEvents(QEventLoop::AllEvents, 10);
  const int staleColumns = litColumns(switching);
  std::printf("workers left: %d, stale columns: %d\n",
              AudioWaveformWidget::activeWorkerCount(), staleColumns);
  if (AudioWaveformWidget::activeWorkerCount() != 0 || staleColumns != 0) {
    std::fprintf(stderr, "FAIL: abandoned waveform workers leaked or drew stale peaks\n");
    return 1;
  }
  AudioWaveformWidget::setWorkerStartHookForTesting({});
  std::printf("PASS\n");
  return 0;
}
