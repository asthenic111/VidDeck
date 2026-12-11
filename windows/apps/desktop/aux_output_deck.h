#pragma once

#include "multi_output_settings.h"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QString>

#include <gst/gst.h>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QTimer;
class QWidget;

namespace vtrpon {

struct AuxOutputLink;
struct AuxSource;

// Playback engine for output 2 or 3 in multi-output mode: one file at a time
// to a monitor (fullscreen window) or an NDI sender, with a
// four-corner keystone (GL shader) and optional audio to a WASAPI device.
//
// VidDeck 1.26: two parts. The output pipeline (sink, keystone, audio) stays
// open while the output is enabled; files are decoded by source pipelines
// that hand their frames to it. A source can be prepared (prerolled, paused)
// before its TAKE, so a TAKE starts it at once with no black and the NDI
// sender / window is never reopened. Both run on the system
// clock (the clock of ON AIR).
class AuxOutputDeck final : public QObject {
  Q_OBJECT
public:
  enum class State { Idle, Loading, Paused, Playing, Ended, Error };
  Q_ENUM(State)

  // VidDeck 1.26: loop of a REPEAT clip inside the file (seamless segment
  // loop, no seek at the wrap). outMs <= inMs: no loop.
  struct Loop {
    qint64 inMs = 0;
    qint64 outMs = -1;
    bool on() const { return outMs > inMs; }
    bool operator==(const Loop &other) const {
      return on() == other.on() && (!on() || (inMs == other.inMs && outMs == other.outMs));
    }
  };

  explicit AuxOutputDeck(int index, QObject *parent = nullptr);
  ~AuxOutputDeck() override;

  void applyConfig(const AuxOutputConfig &config);
  const AuxOutputConfig &config() const { return config_; }

  // Loads a file and starts at startMs (paused unless play is true). A file
  // prepared with the same loop starts at once.
  // VidDeck 1.34.3: channelGains is the clip's AUDIO CH selection and trims
  // (vtrpon::itemChannelGains as text): an unchecked channel is removed right
  // after decoding, as on OUT 1. Empty = all channels.
  bool take(const QString &path, bool play, qint64 startMs = 0, Loop loop = {},
            const QString &channelGains = {});
  // VidDeck 1.26: decodes the next file in the background, paused at startMs.
  void prepare(const QString &path, qint64 startMs, Loop loop = {}, const QString &channelGains = {});
  // Changes the channel selection of the clip being played (EDIT changes).
  void setChannelGains(const QString &channelGains);
  QString channelGains() const;
  void cancelPrepare();
  // True when take(path, ...) would start the prepared source.
  bool prepared(const QString &path, Loop loop = {}) const;
  void play();
  void pause();
  void stop(); // black
  void seek(qint64 positionMs);
  // VidDeck 1.26: a playing deck that is ahead waits this long (the frame
  // stays) and runs on: exact, no seek. Stays State::Playing meanwhile.
  void hold(qint64 ms);
  bool holding() const { return holdGeneration_ != 0; }
  void setKeystone(const KeystoneCorners &corners);     // the display
  void setNdiKeystone(const KeystoneCorners &corners);  // VidDeck 1.39.0
  // VidDeck 1.26: when the chosen audio device disappears (HDMI unplugged),
  // the picture keeps running and the sound moves to the Windows default
  // device (if true) or stays silent.
  // Read when the device is lost (Settings > Audio may change meanwhile);
  // unset = follow.
  void setFollowDefaultAudioProvider(std::function<bool()> follow) { followDefaultAudio_ = std::move(follow); }
  bool audioOnDefaultFallback() const { return audioFallback_; }
  // Crosshatch test pattern through the keystone while it is adjusted. With
  // nothing loaded, the pattern is drawn on black.
  // ndi: the NDI picture (its keystone) instead of the display (VidDeck 1.39.0).
  void setCrosshatch(bool enabled, bool ndi = false);

  State state() const { return state_; }
  QString currentPath() const;
  bool looping() const;
  // Position of the frame on the output (the output latency is taken off
  // while playing), -1 = none.
  qint64 positionMs() const;
  qint64 durationMs() const;
  QString errorText() const { return error_; }
  QString targetDescription() const;
  // VidDeck 1.24: small copy of the output for the ON AIR quad monitor
  // (latest frame, null when stopped) and single-frame steps.
  QImage previewFrame();
  void stepFrames(int frames);
  // VidDeck 1.25: black picture and no sound while the clip stays loaded
  // (before / after its span in a MULTI row).
  void setBlank(bool blank);
  // VidDeck 1.32.0: OUT 1's FTB (0..1, picture and sound) and master MUTE
  // apply to this output too.
  void setFtbCoverage(double coverage);
  void setMasterMuted(bool muted);
  double ftbCoverage() const { return ftb_; }
  bool masterMuted() const { return masterMuted_; }
  // Media position of the last preview frame (what the output shows), -1 = none.
  qint64 previewPositionMs() const { return previewPositionMs_; }
  bool blank() const { return blank_; }
  // VidDeck 1.26: the output pipeline is open (diagnostics / tests).
  bool outputOpen() const { return output_ != nullptr; }
  qint64 outputLatencyMs() const { return outputLatencyMs_; }
  bool outputRunning() const;
  quint64 framesSent() const; // frames handed to the output pipeline
  int outputBuilds() const { return outputBuilds_; } // picture pipeline opened n times
  bool audioOpen() const { return audioOutput_ != nullptr; }
  // VidDeck 1.29: the fullscreen window of a Monitor target (View menu).
  QWidget *outputWindow() const;

signals:
  void stateChanged();
  void ended();

private:
  // Output pipeline.
  bool ensureOutput();
  bool buildOutput();
  QString outputVideoDescription(); // empty on error (error_ set)
  QString outputAudioDescription() const;
  void destroyOutput();
  void outputSize(int *width, int *height) const;
  // Sources.
  std::shared_ptr<AuxSource> createSource(const QString &path, qint64 startMs, Loop loop, const QString &channelGains);
  void startSource(const std::shared_ptr<AuxSource> &source);
  void activate(const std::shared_ptr<AuxSource> &source);
  void retire(std::shared_ptr<AuxSource> &source);
  void sourceSeek(AuxSource &source, qint64 positionMs, bool flush);
  void pollBus();
  bool pollSource(std::shared_ptr<AuxSource> &source, bool current);
  void pollOutput();
  void updateOutputLatency(bool recalculate);  // VidDeck 1.31.0: on a worker
  void keepAlive();
  void setState(State state);
  void ensureWindow();
  // VidDeck 1.30.0: a display output set to "None" (plays, no window).
  bool displayNone() const {
    return config_.target == AuxOutputTarget::Monitor && config_.screenName == auxScreenNone();
  }
  // VidDeck 1.39.0: a display and an NDI destination can run together.
  bool showsScreen() const {
    return config_.target == AuxOutputTarget::Monitor && config_.screenName != auxScreenNone();
  }
  bool sendsNdi() const { return !config_.ndiName.isEmpty(); }
  void applyKeystoneUniforms();
  void applyAspect(); // VidDeck 1.29: Monitor target, keep 16:9 or stretch
  void refreshOutputPicture(); // shows a uniform change while no frames run
  static GstBusSyncReply busSync(GstBus *bus, GstMessage *message, gpointer data);

  void endHold();
  void audioDeviceFailed(const QString &detail);
  void buildAudioOutput();
  void destroyAudioOutput();
  void pollAudioOutput();
  void checkAudioDeviceBack();
  std::function<bool()> followDefaultAudio_;
  GstElement *audioOutput_ = nullptr; // WASAPI audio pipeline
  QTimer *audioReturnTimer_ = nullptr;
  bool audioDeviceLost_ = false;   // chosen device lost, staying silent
  QElapsedTimer audioReopenClock_;
  int outputBuilds_ = 0;
  bool audioFallback_ = false;
  double ftb_ = 0.0;
  bool masterMuted_ = false;
  void applyVolume();     // configured device lost: default device used
  bool audioReopenPending_ = false;
  quint64 holdGeneration_ = 0;
  quint64 holdCounter_ = 0;
  int index_ = 0;
  AuxOutputConfig config_;
  std::shared_ptr<AuxOutputLink> link_;
  GstElement *output_ = nullptr;
  GstElement *shader_ = nullptr;
  GstElement *ndiShader_ = nullptr;  // VidDeck 1.39.0: NDI beside a display
  GstElement *audioVolume_ = nullptr;
  std::shared_ptr<AuxSource> current_;
  std::shared_ptr<AuxSource> standby_;
  QImage preview_;
  bool blank_ = false;
  bool black_ = true; // nothing loaded: the output shows black
  qint64 previewPositionMs_ = -1;
  quint64 previewPts_ = ~quint64(0);
  qint64 outputLatencyMs_ = 0;
  int outputWidth_ = 1920;
  int outputHeight_ = 1080;
  QTimer *busTimer_ = nullptr;
  QTimer *keepAliveTimer_ = nullptr;
  QPointer<QWidget> window_;
  std::atomic<guintptr> windowHandle_{0};
  State state_ = State::Idle;
  QString error_;
  bool crosshatch_ = false;
  bool crosshatchNdi_ = false;  // VidDeck 1.39.0: on the NDI picture, not the display
  // VidDeck 1.14.1: glimagesink subclasses the output window. A new sink
  // must not attach before the previous one (torn down on a worker) has
  // released it; an NDI sender name is exclusive too.
  std::shared_ptr<std::atomic<int>> teardowns_ = std::make_shared<std::atomic<int>>(0);
  struct LatencyJob {
    std::atomic<bool> running{false};
    std::atomic<bool> again{false};
    std::atomic<bool> recalculate{false};
  };
  std::shared_ptr<LatencyJob> latencyJob_ = std::make_shared<LatencyJob>();
};

} // namespace vtrpon
