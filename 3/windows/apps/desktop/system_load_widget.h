#pragma once

#include <QWidget>
#include <QElapsedTimer>
#include <QString>

#include <optional>

class QThread;
class QLabel;

class SystemLoadWidget final : public QWidget {
public:
  explicit SystemLoadWidget(QWidget *parent = nullptr);
  ~SystemLoadWidget() override;
  void setFullscreenOutput(quint64 presentedFrames, const QSize &resolution);
  // VidDeck 1.33.0: frames the ON AIR preview monitor has shown so far;
  // onAir false = nothing playing (shows --).
  void setPreviewFrames(quint64 shownFrames, bool onAir);
  // VidDeck playout health: estimated A/V offset (audio later = positive),
  // spread between audio outputs (hidden when there is only one) and frames
  // dropped since the current item went ON AIR.
  struct PlayoutHealth {
    bool onAir = false;
    std::optional<int> avOffsetMs;
    std::optional<int> outputSpreadMs;
    quint64 droppedFrames = 0;
    QString detail;
  };
  void setPlayoutHealth(const PlayoutHealth &health);

private:
  QThread *sampler_ = nullptr;
  QLabel *fullscreenOutput_ = nullptr;
  QLabel *previewOutput_ = nullptr;
  QElapsedTimer previewClock_;
  quint64 previousPreviewFrames_ = 0;
  QLabel *avSync_ = nullptr;
  QLabel *ioSync_ = nullptr;
  QLabel *frameDrops_ = nullptr;
  QElapsedTimer fullscreenClock_;
  quint64 previousPresentedFrames_ = 0;
  QSize fullscreenResolution_;
};
