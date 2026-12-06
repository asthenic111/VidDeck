#include "program_audio_device_follower.h"

#include <QDebug>
#include <QMetaObject>
#include <QPointer>

#include <algorithm>
#include <mutex>
#include <thread>

#include <windows.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

namespace {

constexpr qint64 kAnnouncementDedupMs = 10000;

bool sameId(const QString &left, const QString &right)
{
  return left.compare(right, Qt::CaseInsensitive) == 0;
}

bool contains(const QList<AudioOutputDevice> &devices, const QString &id)
{
  return !id.isEmpty() && std::any_of(devices.cbegin(), devices.cend(),
      [&id](const AudioOutputDevice &device) { return sameId(device.id, id); });
}

} // namespace

ProgramAudioDeviceFollower::ProgramAudioDeviceFollower(QObject *parent) : QObject(parent) {}

QString ProgramAudioDeviceFollower::nameOf(const QString &id) const
{
  if (id.isEmpty()) return QStringLiteral("(none)");
  for (const auto &device : knownDevices_)
    if (sameId(device.id, id)) return device.name;
  return id;
}

void ProgramAudioDeviceFollower::deviceLost(const QString &detail, const QString &appliedId,
                                            const Context &context)
{
  const bool onDefault = context.savedProgramId.isEmpty();
  qWarning().noquote() << "AUDIO_DEVICE lost device="
                       << (appliedId.isEmpty()
                               ? QStringLiteral("Windows default \"%1\"").arg(nameOf(knownDefaultId_))
                               : QStringLiteral("\"%1\"").arg(nameOf(appliedId)))
                       << "reason=" << detail
                       << "follow=" << (onDefault && context.follow ? "yes" : onDefault ? "off" : "selected-device");
  pending_ = Pending::Lost;
  lostDetail_ = detail;
  reopenSent_ = false; // a failed sink needs a new reopen
}

void ProgramAudioDeviceFollower::defaultDeviceChanged(const QString &newDefaultId,
                                                      const Context &context)
{
  qInfo().noquote() << "AUDIO_DEVICE Windows default changed old=" << nameOf(knownDefaultId_)
                    << knownDefaultId_ << "new=" << nameOf(newDefaultId) << newDefaultId;
  if (!context.savedProgramId.isEmpty()) {
    qInfo().noquote() << "AUDIO_DEVICE ON AIR uses a selected device; it stays on"
                      << nameOf(context.savedProgramId);
    return;
  }
  if (!context.follow) {
    qInfo() << "AUDIO_DEVICE following the default device is off; ON AIR audio is not moved";
    return;
  }
  if (pending_ == Pending::None) previousDefaultId_ = knownDefaultId_;
  if (pending_ != Pending::Lost) pending_ = Pending::DefaultChanged;
  expectedDefaultId_ = newDefaultId;
  staleEnumerations_ = 0;
  // No default device left: nothing to open. The enumeration that follows
  // reports the loss.
  if (!newDefaultId.isEmpty()) {
    reopenSent_ = true;
    emit reopenRequested();
  }
}

bool ProgramAudioDeviceFollower::devicesRefreshed(const QList<AudioOutputDevice> &devices,
                                                  const QString &defaultId,
                                                  const Context &context)
{
  const QString previousKnown = knownDefaultId_;
  const QList<AudioOutputDevice> previousDevices = knownDevices_;
  knownDevices_ = devices;
  knownDefaultId_ = defaultId;
  if (pending_ == Pending::None) return false;
  // An enumeration started before the change still shows the old default:
  // wait for the next one (the caller refreshes again while pending()).
  if (pending_ == Pending::DefaultChanged && !sameId(defaultId, expectedDefaultId_)
      && ++staleEnumerations_ < 5) {
    return false;
  }
  const Pending pending = pending_;
  const bool reopenSent = reopenSent_;
  pending_ = Pending::None;
  reopenSent_ = false;
  const QString oldId = pending == Pending::DefaultChanged ? previousDefaultId_ : previousKnown;
  QString oldName = oldId;
  for (const auto &device : previousDevices)
    if (sameId(device.id, oldId)) oldName = device.name;
  if (!context.savedProgramId.isEmpty() || !context.follow) {
    if (pending == Pending::Lost) emit restartRecommended(false);
    return false;
  }
  if (!contains(devices, defaultId)) {
    qWarning().noquote() << "AUDIO_DEVICE no Windows default device; ON AIR audio is unavailable"
                         << "old=" << oldName;
    emit restartRecommended(false);
    return false;
  }
  // A failed sink must be opened again; after a default change the reopen
  // has already been requested. A device that fails again right after it was
  // reopened for an error is not retried in a loop.
  if (pending == Pending::Lost && !reopenSent) {
    if (lostReopen_.isValid() && lostReopen_.elapsed() < kAnnouncementDedupMs
        && sameId(lostReopenId_, defaultId)) {
      qWarning().noquote() << "AUDIO_DEVICE the default device failed again after a reopen;"
                              " ON AIR audio is unavailable" << nameOf(defaultId);
      emit restartRecommended(false);
      return false;
    }
    lostReopenId_ = defaultId;
    lostReopen_.start();
    emit reopenRequested();
  }
  const bool sameDevice = sameId(oldId, defaultId);
  const bool oldRemoved = !oldId.isEmpty() && !contains(devices, oldId);
  qWarning().noquote() << "AUDIO_DEVICE ON AIR audio moved old=" << oldName << oldId
                       << "new=" << nameOf(defaultId) << defaultId << "reason="
                       << (pending == Pending::Lost ? QStringLiteral("device error: ") + lostDetail_
                                                    : QStringLiteral("Windows default device changed"))
                       << "oldRemoved=" << oldRemoved;
  // The old sink's error can arrive just after a default change was
  // already announced: one physical event, one notice.
  const bool repeated = pending == Pending::Lost && announced_.isValid()
      && announced_.elapsed() < kAnnouncementDedupMs && sameId(announcedId_, defaultId);
  if (!repeated) {
    announcedId_ = defaultId;
    announced_.start();
    emit switchedToDefault(nameOf(defaultId), sameDevice);
    // A deliberate change of the Windows default (old device still present)
    // is like a settings change; a lost device asks for a restart.
    if (pending == Pending::Lost || oldRemoved) emit restartRecommended(true);
  }
  return true;
}

void ProgramAudioDeviceFollower::enumerationFailed()
{
  if (pending_ == Pending::Lost) emit restartRecommended(false);
  pending_ = Pending::None;
  reopenSent_ = false;
}

// ---------------------------------------------------------------------------

struct DefaultAudioDeviceWatcher::State {
  std::mutex mutex;
  DefaultAudioDeviceWatcher *owner = nullptr; // cleared before the owner dies
  QString lastId;
  std::thread thread;
  HANDLE stopEvent = nullptr;

  void deliver(const QString &id)
  {
    std::lock_guard lock(mutex);
    if (!owner || sameId(id, lastId)) return;
    lastId = id;
    QPointer<DefaultAudioDeviceWatcher> target(owner);
    QMetaObject::invokeMethod(owner, [target, id] {
      if (target) emit target->defaultRenderDeviceChanged(id);
    }, Qt::QueuedConnection);
  }
};

namespace {

class NotificationClient final : public IMMNotificationClient {
public:
  explicit NotificationClient(std::shared_ptr<DefaultAudioDeviceWatcher::State> state)
    : state_(std::move(state)) {}

  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references_); }
  ULONG STDMETHODCALLTYPE Release() override
  {
    const ULONG count = InterlockedDecrement(&references_);
    if (count == 0) delete this;
    return count;
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **object) override
  {
    if (!object) return E_POINTER;
    if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
      *object = static_cast<IMMNotificationClient *>(this);
      AddRef();
      return S_OK;
    }
    *object = nullptr;
    return E_NOINTERFACE;
  }
  HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role,
                                                   LPCWSTR id) override
  {
    // wasapi2sink opens the eConsole default; Windows changes eConsole and
    // eMultimedia together. Duplicates are dropped by id.
    if (flow == eRender && (role == eConsole || role == eMultimedia))
      state_->deliver(id ? QString::fromWCharArray(id) : QString());
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override
  {
    return S_OK;
  }

private:
  ~NotificationClient() = default;
  std::shared_ptr<DefaultAudioDeviceWatcher::State> state_;
  volatile LONG references_ = 1;
};

} // namespace

DefaultAudioDeviceWatcher::DefaultAudioDeviceWatcher(QObject *parent)
  : QObject(parent), state_(std::make_shared<State>()) {}

DefaultAudioDeviceWatcher::~DefaultAudioDeviceWatcher() { stop(); }

void DefaultAudioDeviceWatcher::start()
{
  if (state_->thread.joinable()) return;
  state_->stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!state_->stopEvent) return;
  {
    std::lock_guard lock(state_->mutex);
    state_->owner = this;
  }
  auto state = state_;
  try {
    state_->thread = std::thread([state] {
      if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
      {
        Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                       IID_PPV_ARGS(&enumerator)))) {
          Microsoft::WRL::ComPtr<IMMDevice> device;
          if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
            LPWSTR id = nullptr;
            if (SUCCEEDED(device->GetId(&id))) {
              std::lock_guard lock(state->mutex);
              state->lastId = QString::fromWCharArray(id);
              CoTaskMemFree(id);
            }
          }
          auto *client = new NotificationClient(state);
          const bool registered = SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(client));
          if (!registered) qWarning() << "AUDIO_DEVICE default device notifications unavailable";
          WaitForSingleObject(state->stopEvent, INFINITE);
          if (registered) enumerator->UnregisterEndpointNotificationCallback(client);
          client->Release();
        }
      }
      CoUninitialize();
    });
  } catch (const std::system_error &error) {
    qWarning() << "AUDIO_DEVICE could not start the default device watcher:" << error.what();
  }
}

void DefaultAudioDeviceWatcher::stop()
{
  {
    std::lock_guard lock(state_->mutex);
    state_->owner = nullptr;
  }
  if (state_->stopEvent) SetEvent(state_->stopEvent);
  if (state_->thread.joinable()) state_->thread.join();
  if (state_->stopEvent) {
    CloseHandle(state_->stopEvent);
    state_->stopEvent = nullptr;
  }
}
