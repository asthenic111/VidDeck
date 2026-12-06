#include "controller_settings.h"
#include "switcher_control.h"
#include "controller_operations.h"
#include <QDateTime>
#include <QScopedValueRollback>
#include <utility>

#include "program_playout_controller.h"
#include "roland_v8hd_midi_switcher.h"
#include "roland_vr50hd_lan_switcher.h"
#include "roland_remote_switcher.h"
#include <QJsonObject>

#include <QDebug>
#include <QSettings>
#include <QThread>
#include <atomic>
#include <utility>

namespace {

const QString kRolandEnabledKey =
    QStringLiteral("switcher/rolandV8Hd/enabled");
const QString kRolandSourceNumberKey =
    QStringLiteral("switcher/rolandV8Hd/sourceNumber");
const QString kTakeProgramWhenOnAirKey =
    QStringLiteral("switcher/rolandV8Hd/takeProgramWhenOnAir");
const QString kTakeOnAirWhenProgramSelectedKey =
    QStringLiteral("switcher/rolandV8Hd/takeOnAirWhenProgramSelected");
const QString kFtbFollowsProgramKey =
    QStringLiteral("switcher/rolandV8Hd/ftbFollowsProgram");
// VidDeck 1.29: ATEM control was removed; its saved keys are dropped.
const QString kRetiredAtemGroup = QStringLiteral("switcher/atem");

QSettings controllerSettings() {
#ifdef VTRPON_SWITCHER_SETTINGS_TEST_HOOK
  // Tests only: the shipping app always uses user.ini.
  const QString overrideFile =
      qEnvironmentVariable("VTRPON_SWITCHER_SETTINGS_FILE").trimmed();
  if (!overrideFile.isEmpty()) {
    return QSettings(overrideFile, QSettings::IniFormat);
  }
#endif
  return vtrpon::makeControllerSettings();
}

int clampRolandSourceNumber(int value) {
  return qBound(1, value, 8);
}


} // namespace

namespace vtrpon {

// One event loop serializes replacement, SDK calls and adapter timers. Even a
// slow close completes before the next adapter is opened.
class SwitcherWorker {
public:
  SwitcherWorker() : thread(new QThread), dispatcher(new QObject) {
    dispatcher->moveToThread(thread);
    QObject::connect(thread, &QThread::finished, dispatcher, &QObject::deleteLater);
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    const auto completion = finished;
    QObject::connect(thread, &QThread::finished, [completion] { completion->store(true); });
    thread->start();
  }
  ~SwitcherWorker() { stop(); }
  void stop() {
    if (stopping) return;
    stopping = true;
    QMetaObject::invokeMethod(dispatcher, [] { QThread::currentThread()->quit(); }, Qt::QueuedConnection);
  }
  QThread *thread;
  QObject *dispatcher;
  std::shared_ptr<std::atomic_bool> finished = std::make_shared<std::atomic_bool>(false);
  bool stopping = false;
};

namespace {
class WorkerSwitcher final : public SwitcherDevice {
public:
  using Factory = std::function<SwitcherDevice *(bool, QObject *)>;
  WorkerSwitcher(Factory factory, const SwitcherControlSettings &settings, bool receive)
      : factory_(std::move(factory)), settings_(settings), receive_(receive) {}
  ~WorkerSwitcher() override { close(); }
  void cancel() { canceled_.store(true); }
  bool open(QString *) override {
    if (canceled_.load()) return false;
    device_ = factory_ ? factory_(receive_, this)
        : settings_.rolandModel == RolandSwitcherModel::Vr50HdMk2
            ? static_cast<SwitcherDevice *>(new RolandVr50HdLanSwitcher(
                  settings_.rolandVr50HdHost, settings_.rolandVr50HdPort, receive_, this))
            : rolandTransport(settings_.rolandModel, activeRolandSettings(settings_)) == RolandTransport::Midi
                ? static_cast<SwitcherDevice *>(new RolandV8HdMidiSwitcher(settings_.rolandModel,
                      activeRolandSettings(settings_), receive_, this))
                : static_cast<SwitcherDevice *>(new RolandRemoteSwitcher(settings_.rolandModel,
                      activeRolandSettings(settings_), receive_, this));
    connect(device_, &SwitcherDevice::programInputChanged, this, &SwitcherDevice::programInputChanged);
    connect(device_, &SwitcherDevice::diagnosticEvent, this, &SwitcherDevice::diagnosticEvent);
    connect(device_, &SwitcherDevice::errorOccurred, this, &SwitcherDevice::errorOccurred);
    connect(device_, &SwitcherDevice::connectionOpened, this,
            [this](bool ready, const QString &detail) {
              ready_ = ready;
              emit connectionOpened(ready, detail);
            });
    QString detail;
    const bool opened = device_->open(&detail);
    if (!opened || !device_->opensAsynchronously()) {
      ready_ = opened;
      emit connectionOpened(ready_, ready_ ? device_->connectionDetail() : detail);
    }
    return opened;
  }
  void close() override {
    if (!device_) return;
    disconnect(device_, nullptr, this, nullptr);
    device_->close();
    delete std::exchange(device_, nullptr);
    ready_ = false;
  }
  bool setProgramInput(int number, QString *) override {
    QString detail;
    if (canceled_.load()) return false;
    if (!ready_) { emit diagnosticEvent(QStringLiteral("SKIPPED"), QStringLiteral("Input request skipped: connection not ready.")); return true; }
    if (!device_->setProgramInput(number, &detail)) emit errorOccurred(detail);
    return true;
  }
  bool setFadeToBlack(bool enabled, QString *) override {
    QString detail;
    if (canceled_.load()) return false;
    if (!ready_) { emit diagnosticEvent(QStringLiteral("SKIPPED"), QStringLiteral("FTB request skipped: connection not ready.")); return true; }
    if (!device_->setFadeToBlack(enabled, &detail)) emit errorOccurred(detail);
    return true;
  }
private:
  Factory factory_;
  SwitcherControlSettings settings_;
  bool receive_, ready_ = false;
  SwitcherDevice *device_ = nullptr;
  std::atomic_bool canceled_{false};
};

class AsyncSwitcher final : public SwitcherDevice {
public:
  AsyncSwitcher(const std::shared_ptr<SwitcherWorker> &worker, WorkerSwitcher::Factory factory,
                const SwitcherControlSettings &settings, bool receive, QObject *parent)
      : SwitcherDevice(parent), worker_(worker), adapter_(new WorkerSwitcher(std::move(factory), settings, receive)) {
    adapter_->moveToThread(worker_->thread);
    connect(adapter_, &SwitcherDevice::programInputChanged, this, &SwitcherDevice::programInputChanged, Qt::QueuedConnection);
    connect(adapter_, &SwitcherDevice::diagnosticEvent, this, &SwitcherDevice::diagnosticEvent, Qt::QueuedConnection);
    connect(adapter_, &SwitcherDevice::errorOccurred, this, &SwitcherDevice::errorOccurred, Qt::QueuedConnection);
    connect(adapter_, &SwitcherDevice::connectionOpened, this, &SwitcherDevice::connectionOpened, Qt::QueuedConnection);
  }
  ~AsyncSwitcher() override { close(); }
  bool open(QString *) override {
    auto *adapter = adapter_;
    QMetaObject::invokeMethod(adapter, [adapter] { adapter->open(nullptr); }, Qt::QueuedConnection);
    return true;
  }
  void close() override {
    if (!adapter_) return;
    auto *adapter = std::exchange(adapter_, nullptr);
    adapter->cancel();
    disconnect(adapter, nullptr, this, nullptr);
    QMetaObject::invokeMethod(worker_->dispatcher, [adapter] { delete adapter; }, Qt::QueuedConnection);
  }
  bool setProgramInput(int number, QString *) override {
    if (!adapter_) return false;
    auto *adapter = adapter_;
    QMetaObject::invokeMethod(adapter, [adapter, number] { adapter->setProgramInput(number, nullptr); }, Qt::QueuedConnection);
    return true;
  }
  bool setFadeToBlack(bool enabled, QString *) override {
    if (!adapter_) return false;
    auto *adapter = adapter_;
    QMetaObject::invokeMethod(adapter, [adapter, enabled] { adapter->setFadeToBlack(enabled, nullptr); }, Qt::QueuedConnection);
    return true;
  }
private:
  std::shared_ptr<SwitcherWorker> worker_;
  WorkerSwitcher *adapter_;
};
}

SwitcherControlSettings loadSwitcherControlSettings() {
  const QSettings settings = controllerSettings();
  SwitcherControlSettings result;
  result.rolandV8HdEnabled =
      settings.value(kRolandEnabledKey, false).toBool();
  result.rolandModel = rolandSwitcherModel(settings.value("switcher/roland/model").toString());
  const auto profiles = QJsonObject::fromVariantMap(settings.value("switcher/roland/profiles").toMap());
  for (auto it = profiles.begin(); it != profiles.end(); ++it) {
    if (isRolandSwitcherModel(it.key()) && it.value().isObject())
      result.rolandProfiles.insert(it.key(), normalizeRolandSettings(rolandSwitcherModel(it.key()), rolandSettingsFromJson(it.value().toObject())));
  }
  result.rolandVr50HdHost = settings.value("switcher/rolandVr50Hd/host").toString().trimmed();
  result.rolandVr50HdPort = qBound(1, settings.value("switcher/rolandVr50Hd/port", 8023).toInt(), 65535);
  result.rolandVr50HdSourceNumber = qBound(1, settings.value("switcher/rolandVr50Hd/sourceNumber", 1).toInt(), 4);
  result.rolandVr50HdTakeProgramWhenOnAir = settings.value("switcher/rolandVr50Hd/takeProgramWhenOnAir", false).toBool();
  result.rolandVr50HdTakeOnAirWhenProgramSelected = settings.value("switcher/rolandVr50Hd/takeOnAirWhenProgramSelected", false).toBool();
  result.rolandVr50HdFtbFollowsProgram = settings.value("switcher/rolandVr50Hd/ftbFollowsProgram", false).toBool();
  result.rolandV8HdSourceNumber = clampRolandSourceNumber(
      settings.value(kRolandSourceNumberKey, 1).toInt());
  result.takeProgramWhenOnAir =
      settings.value(kTakeProgramWhenOnAirKey, false).toBool();
  result.takeOnAirWhenProgramSelected =
      settings.value(kTakeOnAirWhenProgramSelectedKey, false).toBool();
  result.ftbFollowsProgram =
      settings.value(kFtbFollowsProgramKey, false).toBool();
  return result;
}

bool saveSwitcherControlSettings(const SwitcherControlSettings &settings) {
  QSettings store = controllerSettings();
  store.setValue(kRolandEnabledKey, settings.rolandV8HdEnabled);
  store.setValue("switcher/roland/model", rolandSwitcherProfile(settings.rolandModel).id);
  QJsonObject profiles;
  for (auto it = settings.rolandProfiles.begin(); it != settings.rolandProfiles.end(); ++it)
    if (isRolandSwitcherModel(it.key())) profiles.insert(it.key(), rolandSettingsJson(normalizeRolandSettings(rolandSwitcherModel(it.key()), it.value()), true));
  store.setValue("switcher/roland/profiles", profiles.toVariantMap());
  store.setValue("switcher/rolandVr50Hd/host", settings.rolandVr50HdHost.trimmed());
  store.setValue("switcher/rolandVr50Hd/port", qBound(1, settings.rolandVr50HdPort, 65535));
  store.setValue("switcher/rolandVr50Hd/sourceNumber", qBound(1, settings.rolandVr50HdSourceNumber, 4));
  store.setValue("switcher/rolandVr50Hd/takeProgramWhenOnAir", settings.rolandVr50HdTakeProgramWhenOnAir);
  store.setValue("switcher/rolandVr50Hd/takeOnAirWhenProgramSelected", settings.rolandVr50HdTakeOnAirWhenProgramSelected);
  store.setValue("switcher/rolandVr50Hd/ftbFollowsProgram", settings.rolandVr50HdFtbFollowsProgram);
  store.setValue(kRolandSourceNumberKey,
                 clampRolandSourceNumber(settings.rolandV8HdSourceNumber));
  store.setValue(kTakeProgramWhenOnAirKey, settings.takeProgramWhenOnAir);
  store.setValue(kTakeOnAirWhenProgramSelectedKey,
                 settings.takeOnAirWhenProgramSelected);
  store.setValue(kFtbFollowsProgramKey, settings.ftbFollowsProgram);
  store.remove(kRetiredAtemGroup);
  store.sync();
  return store.status() == QSettings::NoError;
}

RolandModelSettings activeRolandSettings(const SwitcherControlSettings &s) {
  RolandModelSettings result;
  if (s.rolandModel == RolandSwitcherModel::V8Hd) {
    result.sourceNumber = s.rolandV8HdSourceNumber;
    result.takeProgramWhenOnAir = s.takeProgramWhenOnAir;
    result.takeOnAirWhenProgramSelected = s.takeOnAirWhenProgramSelected;
    result.ftbFollowsProgram = s.ftbFollowsProgram;
  } else if (s.rolandModel == RolandSwitcherModel::Vr50HdMk2) {
    result.host = s.rolandVr50HdHost; result.port = s.rolandVr50HdPort;
    result.sourceNumber = s.rolandVr50HdSourceNumber;
    result.takeProgramWhenOnAir = s.rolandVr50HdTakeProgramWhenOnAir;
    result.takeOnAirWhenProgramSelected = s.rolandVr50HdTakeOnAirWhenProgramSelected;
    result.ftbFollowsProgram = s.rolandVr50HdFtbFollowsProgram;
  } else result = s.rolandProfiles.value(QLatin1String(rolandSwitcherProfile(s.rolandModel).id));
  return normalizeRolandSettings(s.rolandModel, result);
}
void setActiveRolandSettings(SwitcherControlSettings &s, const RolandModelSettings &value) {
  const auto m = normalizeRolandSettings(s.rolandModel, value);
  if (s.rolandModel == RolandSwitcherModel::V8Hd) {
    s.rolandV8HdSourceNumber = m.sourceNumber; s.takeProgramWhenOnAir = m.takeProgramWhenOnAir;
    s.takeOnAirWhenProgramSelected = m.takeOnAirWhenProgramSelected; s.ftbFollowsProgram = m.ftbFollowsProgram;
  } else if (s.rolandModel == RolandSwitcherModel::Vr50HdMk2) {
    s.rolandVr50HdHost = m.host; s.rolandVr50HdPort = m.port;
    s.rolandVr50HdSourceNumber = m.sourceNumber; s.rolandVr50HdTakeProgramWhenOnAir = m.takeProgramWhenOnAir;
    s.rolandVr50HdTakeOnAirWhenProgramSelected = m.takeOnAirWhenProgramSelected; s.rolandVr50HdFtbFollowsProgram = m.ftbFollowsProgram;
  } else s.rolandProfiles.insert(QLatin1String(rolandSwitcherProfile(s.rolandModel).id), m);
}

SwitcherController::SwitcherController(
    ProgramPlayoutController *programController, QObject *parent)
    : QObject(parent), programController_(programController),
      settings_(loadSwitcherControlSettings()) {
  if (programController_) {
    connect(programController_, SIGNAL(onAirChanged(bool)), this,
            SLOT(handleProgramOnAirChanged(bool)));
    connect(programController_, SIGNAL(ftbChanged(bool)), this,
            SLOT(handleProgramFtbChanged(bool)));
  }
  rebuildDevice();
}

SwitcherController::~SwitcherController() {
  requestShutdown();
}

void SwitcherController::requestShutdown() {
  if (shutdownRequested_) return;
  checkSession_.stop(QStringLiteral("Application shutdown."));
  shutdownRequested_ = true;
  ++deviceGeneration_;
  if (device_) {
    auto *oldDevice = device_;
    device_ = nullptr;
    disconnect(oldDevice, nullptr, this, nullptr);
    oldDevice->close();
  }
  if (worker_) worker_->stop();
}

bool SwitcherController::isShutdownComplete() const {
  return !worker_ || worker_->finished->load();
}

void SwitcherController::applySettings(
    const SwitcherControlSettings &settings) {
  if (shutdownRequested_) return;
  SwitcherControlSettings normalized = settings;
  normalized.rolandV8HdSourceNumber =
      clampRolandSourceNumber(normalized.rolandV8HdSourceNumber);
  normalized.rolandVr50HdHost = normalized.rolandVr50HdHost.trimmed();
  normalized.rolandVr50HdPort = qBound(1, normalized.rolandVr50HdPort, 65535);
  normalized.rolandVr50HdSourceNumber = qBound(1, normalized.rolandVr50HdSourceNumber, 4);
  if (settings_ == normalized) {
    return;
  }
  const auto before = activeRolandSettings(settings_);
  const auto after = activeRolandSettings(normalized);
  if (checkSession_.active() && (settings_.rolandModel != normalized.rolandModel || before != after ||
      settings_.rolandV8HdEnabled != normalized.rolandV8HdEnabled))
    checkSession_.stop(QStringLiteral("Switcher settings changed. Start a new report for the new configuration."));
  const bool deviceEnableChanged =
      settings_.rolandV8HdEnabled != normalized.rolandV8HdEnabled;
  const bool receiveModeChanged =
      settings_.takeOnAirWhenProgramSelected !=
          normalized.takeOnAirWhenProgramSelected ||
      settings_.rolandVr50HdTakeOnAirWhenProgramSelected !=
          normalized.rolandVr50HdTakeOnAirWhenProgramSelected ||
      before.takeOnAirWhenProgramSelected != after.takeOnAirWhenProgramSelected;
  const bool rolandConnectionChanged =
      settings_.rolandModel != normalized.rolandModel ||
      settings_.rolandVr50HdHost != normalized.rolandVr50HdHost ||
      settings_.rolandVr50HdPort != normalized.rolandVr50HdPort ||
      before.sourceNumber != after.sourceNumber || before.host != after.host || before.port != after.port || before.password != after.password ||
      before.serialPort != after.serialPort || before.baudRate != after.baudRate || before.midiDeviceId != after.midiDeviceId ||
      before.useUsbMidi != after.useUsbMidi;
  settings_ = normalized;
  if (deviceEnableChanged || receiveModeChanged || rolandConnectionChanged) {
    rebuildDevice();
  }
}

bool SwitcherController::switcherReady() const { return switcherReady_; }

QString SwitcherController::switcherConnectionDetail() const {
  return switcherConnectionDetail_;
}

void SwitcherController::rebuildDevice() {
  // Invalidate even already queued deliveries before close() can emit signals.
  const quint64 generation = ++deviceGeneration_;
  if (device_) {
    auto *oldDevice = device_;
    device_ = nullptr;
    disconnect(oldDevice, nullptr, this, nullptr);
    oldDevice->close();
    oldDevice->deleteLater();
  }
  if (!settings_.rolandV8HdEnabled) {
    setConnectionState(false, QStringLiteral("Disabled"));
    return;
  }
  if (switcherReleased()) {
    qInfo() << "Switcher control: redundancy primary, the secondary PC controls the Roland";
    setConnectionState(false, QStringLiteral("Released: the secondary PC controls the switcher"));
    return;
  }

  if (!worker_) worker_ = std::make_shared<SwitcherWorker>();
  device_ = new AsyncSwitcher(worker_, deviceFactory_, settings_,
                             activeTakeOnAirWhenProgramSelected(), this);
  connect(device_, &SwitcherDevice::diagnosticEvent, this,
          [this, generation](const QString &kind, const QString &detail) {
            if (generation == deviceGeneration_) checkSession_.append(kind, detail);
          });
  connect(device_, &SwitcherDevice::programInputChanged, this,
          [this, generation](int sourceNumber) {
            if (generation == deviceGeneration_) {
              handleSwitcherProgramInputChanged(sourceNumber);
            }
          });
  connect(device_, &SwitcherDevice::errorOccurred, this,
          [this, generation](const QString &detail) {
            if (generation == deviceGeneration_) {
              reportDeviceError(detail);
            }
          });
  connect(device_, &SwitcherDevice::connectionOpened, this,
          [this, generation](bool ready, const QString &detail) {
            if (generation == deviceGeneration_) setConnectionState(ready, detail);
          });
  QString errorDetail;
  if (!device_->open(&errorDetail)) {
    reportDeviceError(errorDetail);
    setConnectionState(false, errorDetail);
    return;
  }
  setConnectionState(false, QStringLiteral("Connecting"));
}

void SwitcherController::handleProgramOnAirChanged(bool onAir) {
  if (!onAir || suppressProgramToSwitcher_ || followerMuted() || !device_ ||
      !activeTakeProgramWhenOnAir()) {
    return;
  }
  checkSession_.append("ACTION", QStringLiteral("ON AIR -> input %1 requested; device acknowledgement is recorded separately.").arg(activeSourceNumber()));
  QString errorDetail;
  if (!device_->setProgramInput(activeSourceNumber(), &errorDetail)) {
    reportDeviceError(errorDetail);
    setConnectionState(false, errorDetail);
  }
}

void SwitcherController::handleProgramFtbChanged(bool active) {
  if (suppressProgramToSwitcher_ || followerMuted() || !device_ ||
      !activeFtbFollowsProgram()) {
    return;
  }
  checkSession_.append("ACTION", active ? QStringLiteral("FTB ON requested.") : QStringLiteral("FTB OFF requested."));
  QString errorDetail;
  if (!device_->setFadeToBlack(active, &errorDetail)) {
    reportDeviceError(errorDetail);
    setConnectionState(false, errorDetail);
  }
}

void SwitcherController::setOperations(ControllerOperations *operations) {
  operations_ = operations;
}

void SwitcherController::handleSwitcherProgramInputChanged(int sourceNumber) {
  checkSession_.append("INPUT", QStringLiteral("Device input changed to %1").arg(sourceNumber));
  if (!device_ || sender() != device_ || followerMuted() ||
      !settings_.rolandV8HdEnabled ||
      !programController_ || !activeTakeOnAirWhenProgramSelected() ||
      sourceNumber != activeSourceNumber()) {
    return;
  }
  if (syncFollower_) {
    // Secondary following: the primary takes ON AIR, this PC follows it.
    checkSession_.append("ON_AIR", QStringLiteral("ON AIR request forwarded to the primary."));
    emit remoteTakeRequested();
    return;
  }
  QScopedValueRollback<bool> suppress(suppressProgramToSwitcher_, true);
  if (operations_) {
    const bool executed = operations_->executeFrom("Switcher", ControllerOperations::Action::TakeSelectedOnAir).invoked();
    checkSession_.append("ON_AIR", executed ? QStringLiteral("ON AIR operation accepted.") : QStringLiteral("ON AIR operation blocked by the current application state."));
  }
}

bool SwitcherController::controlsRoland() const {
  return settings_.rolandV8HdEnabled;
}

bool SwitcherController::switcherReleased() const {
  return redundancyRole_ == RedundancyRole::Primary && controlsRoland();
}

bool SwitcherController::followerMuted() const {
  return syncFollower_ && redundancyRole_ != RedundancyRole::Secondary;
}

void SwitcherController::setRedundancyRole(RedundancyRole role, int followSource, int leadSource) {
  followSource_ = role == RedundancyRole::Secondary ? qMax(0, followSource) : 0;
  leadSource_ = role == RedundancyRole::Secondary ? qMax(0, leadSource) : 0;
  if (redundancyRole_ == role) return;
  const bool wasReleased = switcherReleased();
  redundancyRole_ = role;
  if (!shutdownRequested_ && wasReleased != switcherReleased()) rebuildDevice();
}

bool SwitcherController::selectProgramInput(int sourceNumber) {
  if (sourceNumber <= 0) return false;
  if (!device_ || !switcherReady_) {
    // Still connecting (or reconnecting): select it once ready.
    if (device_) {
      pendingProgramInput_ = sourceNumber;
      pendingProgramInputSinceMs_ = QDateTime::currentMSecsSinceEpoch();
      checkSession_.append("ACTION", QStringLiteral("Redundancy -> input %1 when connected.").arg(sourceNumber));
      return true;
    }
    return false;
  }
  pendingProgramInput_ = 0;
  checkSession_.append("ACTION", QStringLiteral("Redundancy -> input %1 requested.").arg(sourceNumber));
  QString errorDetail;
  if (!device_->setProgramInput(sourceNumber, &errorDetail)) {
    reportDeviceError(errorDetail);
    setConnectionState(false, errorDetail);
    return false;
  }
  return true;
}

int SwitcherController::activeSourceNumber() const {
  if (redundancyRole_ == RedundancyRole::Secondary && controlsRoland()) {
    const int source = syncFollower_ ? followSource_ : leadSource_;
    if (source > 0) return source;
  }
  return activeRolandSettings(settings_).sourceNumber;
}

bool SwitcherController::activeTakeProgramWhenOnAir() const {
  return activeRolandSettings(settings_).takeProgramWhenOnAir;
}

bool SwitcherController::activeTakeOnAirWhenProgramSelected() const {
  return activeRolandSettings(settings_).takeOnAirWhenProgramSelected;
}

bool SwitcherController::activeFtbFollowsProgram() const {
  const auto model = activeRolandSettings(settings_);
  return model.ftbFollowsProgram && rolandSupportsFade(settings_.rolandModel,
      rolandTransport(settings_.rolandModel, model));
}

void SwitcherController::reportDeviceError(const QString &detail) {
  if (!detail.isEmpty()) {
    checkSession_.append("ERROR", detail);
    qWarning() << "Switcher control:" << detail;
    setConnectionState(false, detail);
  }
}

void SwitcherController::setConnectionState(bool ready,
                                            const QString &detail) {
  if (switcherReady_ == ready && switcherConnectionDetail_ == detail) {
    return;
  }
  checkSession_.append("CONNECTION", (ready ? QStringLiteral("Ready: ") : QStringLiteral("Not ready: ")) + detail);
  switcherReady_ = ready;
  switcherConnectionDetail_ = detail;
  emit connectionStateChanged(switcherReady_, switcherConnectionDetail_);
  if (ready && pendingProgramInput_ > 0) {
    const int input = std::exchange(pendingProgramInput_, 0);
    // Only a connection that comes back quickly may still switch: minutes
    // later the operator may have put something else on Program.
    if (QDateTime::currentMSecsSinceEpoch() - pendingProgramInputSinceMs_ > 10000) {
      checkSession_.append("ACTION", QStringLiteral("Redundancy input %1 dropped (connected too late).").arg(input));
      return;
    }
    QMetaObject::invokeMethod(this, [this, input] { (void)selectProgramInput(input); },
                              Qt::QueuedConnection);
  }
}

void SwitcherController::retryConnection() { if (!shutdownRequested_) rebuildDevice(); }
bool SwitcherController::startCheck() {
  if (shutdownRequested_ || !settings_.rolandV8HdEnabled) return false;
  checkSession_.start(settings_.rolandModel, activeRolandSettings(settings_));
  rebuildDevice();
  return true;
}
void SwitcherController::stopCheck() { checkSession_.stop(); }

} // namespace vtrpon
