#pragma once

// VidDeck 1.15: drives connected Stream Decks. Owns the devices, renders the
// keys from the playout state, and maps presses to the same action ids as
// keyboard shortcuts and MIDI (ControllerShortcuts::triggerAction).

#include "streamdeck_device.h"
#include "streamdeck_render.h"

#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QTimer>

#include <functional>
#include <map>
#include <memory>
#include <optional>

namespace vtrpon {

class StreamDeckController final : public QObject {
  Q_OBJECT
public:
  struct Hooks {
    std::function<streamDeck::DeckState()> state;
    std::function<void(const QString &actionId)> trigger;
    // dialId: ItemVolume, MasterVolume or EditVolume.
    std::function<void(const QString &dialId, int steps)> turnDial;
    std::function<void(const QString &dialId)> resetDial;
  };
  struct Status {
    bool enabled = false;
    bool elgatoSoftwareRunning = false;
    QList<streamDeck::DeviceInfo> connected;
    QStringList failures;   // "<product>: <detail>"
  };
  static constexpr int kRefreshIntervalMs = 125;   // 8 Hz remaining-time tick

  StreamDeckController(std::unique_ptr<streamDeck::Backend> backend, Hooks hooks,
                       QObject *parent = nullptr);
  ~StreamDeckController() override;

  // Re-reads "streamDeck/control" from the controller settings.
  void reload();
  // App exit: blank the decks and stop all I/O. Further calls do nothing.
  void stop();
  Status status() const;
  streamDeck::DeckState currentState() const;
  std::optional<streamDeck::ModelKind> connectedModel() const;
  int currentPage(const QString &path) const;
  // Renders and sends changed images now (after a press / state change).
  void refresh();

signals:
  void statusChanged();

private:
  struct Slot {
    explicit Slot(std::unique_ptr<streamDeck::Device> d)
        : device(std::move(d)), parser(device->model()) {}
    std::unique_ptr<streamDeck::Device> device;
    streamDeck::InputParser parser;
    QJsonObject layout;
    int page = 0;
    bool ready = false;
    QHash<int, QImage> sentKeys;
    QImage sentScreen;
  };
  void devicesEnumerated(const QList<streamDeck::DeviceInfo> &devices, bool elgatoRunning);
  void addDevice(const streamDeck::DeviceInfo &info);
  void removeDevice(const QString &path, bool resetDisplay);
  void scheduleRemoval(const QString &path);
  void closeAll(bool resetDisplay);
  void handleReport(Slot &slot, const QByteArray &report);
  void pressKey(Slot &slot, int key);
  void changePage(Slot &slot, int delta);
  QStringList pageIds(const Slot &slot) const;
  QStringList dialIds(const Slot &slot) const;
  void render(Slot &slot, const streamDeck::DeckState &state);
  void updateTimer();

  std::unique_ptr<streamDeck::Backend> backend_;
  Hooks hooks_;
  QJsonObject config_;
  bool enabled_ = false;
  bool backendRunning_ = false;
  bool stopped_ = false;
  bool elgatoRunning_ = false;
  int brightness_ = 70;
  std::map<QString, std::unique_ptr<Slot>> slots_;
  QHash<QString, QString> failures_;
  QTimer refreshTimer_;
};

} // namespace vtrpon
