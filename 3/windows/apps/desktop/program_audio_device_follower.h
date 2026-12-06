#pragma once

#include "audio_output_settings.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>

#include <memory>

// VidDeck 1.23.1: ON AIR audio on the Windows default device follows a new
// default device (HDMI monitor unplugged, headset connected, ...). This class
// is the policy only: it never opens a device and reads no settings.
//   - the default device changed (IMMNotificationClient): reopen at once;
//   - the PROGRAM sink reported a device error: reopen after the next device
//     enumeration shows a default device;
//   - a device selected in Settings is never replaced here.
class ProgramAudioDeviceFollower final : public QObject {
  Q_OBJECT

public:
  struct Context {
    QString savedProgramId; // empty = Windows default device
    bool follow = true;     // audio/followDefaultDevice
  };

  explicit ProgramAudioDeviceFollower(QObject *parent = nullptr);

  // The PROGRAM sink failed (e.g. WASAPI AUDCLNT_E_DEVICE_INVALIDATED).
  void deviceLost(const QString &detail, const QString &appliedId, const Context &context);
  // The Windows default render device changed ("" = no device left).
  void defaultDeviceChanged(const QString &newDefaultId, const Context &context);
  // A device enumeration finished. Returns true when the PROGRAM output was
  // moved to the default device here (no "output unavailable" notice needed).
  bool devicesRefreshed(const QList<AudioOutputDevice> &devices, const QString &defaultId,
                        const Context &context);
  // The enumeration failed: a pending loss still recommends a restart.
  void enumerationFailed();

  bool pending() const { return pending_ != Pending::None; }

signals:
  // Reopen the ON AIR audio sink on the current Windows default device.
  void reopenRequested();
  // ON AIR audio now plays on this default device (sameDevice: the same
  // default device was opened again).
  void switchedToDefault(const QString &deviceName, bool sameDevice);
  // Show the restart banner. followed: audio continues on the new default.
  void restartRecommended(bool followed);

private:
  enum class Pending { None, Lost, DefaultChanged };
  QString nameOf(const QString &id) const;

  Pending pending_ = Pending::None;
  bool reopenSent_ = false;
  QString lostDetail_;
  QString previousDefaultId_;
  QString knownDefaultId_;
  QString expectedDefaultId_;
  int staleEnumerations_ = 0;
  QList<AudioOutputDevice> knownDevices_;
  QString announcedId_;
  QElapsedTimer announced_;
  QString lostReopenId_;
  QElapsedTimer lostReopen_;
};

// Windows default render device notifications (IMMNotificationClient) on a
// private MTA thread; delivered on the owner's thread. No device is opened.
class DefaultAudioDeviceWatcher final : public QObject {
  Q_OBJECT

public:
  explicit DefaultAudioDeviceWatcher(QObject *parent = nullptr);
  ~DefaultAudioDeviceWatcher() override;
  void start();
  void stop();
  struct State; // shared with the COM notification client

signals:
  void defaultRenderDeviceChanged(const QString &deviceId);

private:
  std::shared_ptr<State> state_;
};
