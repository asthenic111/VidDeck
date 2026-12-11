// VidDeck 1.38.1: the preview output's NDI source end to end: GPU frame ->
// NetworkVideoOutput(true) readback -> preview sender -> found and received
// on this PC through the NDI add-on. Skipped when the add-on (next to the
// executable, as in an installation) or the NDI runtime is missing.
#include "network_video.h"
#include "network_video_addon_api.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLibrary>
#include <QThread>

#include <d3d11.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {
struct Found {
  std::vector<std::string> names;
};
void collectSource(void *user, const char *name) {
  static_cast<Found *>(user)->names.emplace_back(name ? name : "");
}
struct Received {
  int width = 0, height = 0;
  unsigned char b = 0, g = 0, r = 0;
};
void takeVideo(void *user, const VtrPonNetworkVideoFrame *frame) {
  auto *received = static_cast<Received *>(user);
  if (!frame || !frame->data) return;
  received->width = frame->width;
  received->height = frame->height;
  const auto *centre = frame->data + size_t(frame->height / 2) * size_t(frame->stride) + size_t(frame->width / 2) * 4;
  received->b = centre[0];
  received->g = centre[1];
  received->r = centre[2];
}
} // namespace

int main(int argc, char *argv[]) {
  QCoreApplication application(argc, argv);
  if (!QFileInfo::exists(vtrpon::networkVideoAddonPath())) {
    std::printf("SKIP: NDI add-on not installed next to the executable\n");
    return 0;
  }
  QLibrary library(vtrpon::networkVideoAddonPath());
  const auto get = reinterpret_cast<VtrPonGetNetworkVideoApi>(library.resolve("vtrpon_network_video_get_api"));
  const VtrPonNetworkVideoApi *api = get ? get(VTRPON_NETWORK_VIDEO_ABI) : nullptr;
  char message[1024]{};
  void *context = api ? api->create(message, sizeof(message)) : nullptr;
  if (!context) {
    std::printf("SKIP: NDI runtime unavailable: %s\n", message);
    return 0;
  }

  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> immediate;
  if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                               &device, nullptr, &immediate))) {
    std::printf("SKIP: no Direct3D 11 device\n");
    api->destroy(context);
    return 0;
  }
  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = 1920;
  desc.Height = 1080;
  desc.MipLevels = desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  ComPtr<ID3D11Texture2D> texture;
  ComPtr<ID3D11RenderTargetView> view;
  device->CreateTexture2D(&desc, nullptr, &texture);
  device->CreateRenderTargetView(texture.Get(), nullptr, &view);
  const float colour[4] = {1.0F, 0.5F, 0.0F, 1.0F};  // orange: B 0, G 128, R 255
  immediate->ClearRenderTargetView(view.Get(), colour);

  // As in VidDeck: OUT 1's NDI source runs at the same time.
  vtrpon::NetworkVideoSettings onAir;
  onAir.outputEnabled = true;
  onAir.outputName = QStringLiteral("VidDeck-NDI-OUTPUT-LOOPBACK");
  vtrpon::applyNetworkVideoSettings(onAir);
  vtrpon::NetworkVideoOutput onAirOutput(false);
  const QByteArray name = QByteArrayLiteral("VidDeck-NDI-PREVIEW-LOOPBACK");
  vtrpon::setPreviewNetworkVideoOutput(true, QString::fromLatin1(name));
  vtrpon::NetworkVideoOutput output(true);
  QElapsedTimer clock;
  clock.start();
  while (!vtrpon::previewNetworkVideoGeneration() && clock.elapsed() < 15000) {
    QThread::msleep(20);
    QCoreApplication::processEvents();
  }
  int failures = 0;
  const auto state = vtrpon::previewNetworkVideoState();
  std::printf("preview sender: generation=%llu name='%s' error='%s'\n",
              static_cast<unsigned long long>(vtrpon::previewNetworkVideoGeneration()),
              state.name.toUtf8().constData(), state.error.toUtf8().constData());
  if (!vtrpon::previewNetworkVideoGeneration()) {
    std::printf("FAIL: the preview sender did not start\n");
    ++failures;
  }

  std::atomic_bool stop{false};
  QThread *feeder = QThread::create([&] {
    while (!stop.load()) {
      output.publish(view.Get(), nullptr, 0);
      onAirOutput.publish(view.Get(), view.Get(), 0);
      immediate->Flush();
      QThread::msleep(16);
    }
  });
  feeder->start();

  std::string fullName;
  clock.restart();
  while (failures == 0 && fullName.empty() && clock.elapsed() < 20000) {
    Found found;
    api->findSources(context, collectSource, &found);
    for (const auto &candidate : found.names)
      if (candidate.find(name.constData()) != std::string::npos) fullName = candidate;
    if (fullName.empty()) QThread::msleep(250);
  }
  std::printf("found: '%s' after %lld ms\n", fullName.c_str(), static_cast<long long>(clock.elapsed()));
  if (failures == 0 && fullName.empty()) {
    std::printf("FAIL: the preview source was not found on this PC\n");
    ++failures;
  }
  Received received;
  if (!fullName.empty()) {
    void *receiver = api->createReceiver(context, fullName.c_str(), 0);
    clock.restart();
    while (receiver && received.width == 0 && clock.elapsed() < 10000)
      api->receive(context, receiver, 0, takeVideo, nullptr, &received, 500);
    if (receiver) api->destroyReceiver(context, receiver);
    std::printf("received: %dx%d centre BGR %u,%u,%u\n", received.width, received.height,
                received.b, received.g, received.r);
    if (received.width != 1920 || received.height != 1080 || received.r < 240 || received.b > 15) {
      std::printf("FAIL: no picture, or not the frame that was sent\n");
      ++failures;
    }
  }
  stop.store(true);
  feeder->wait();
  delete feeder;
  const auto after = vtrpon::previewNetworkVideoState();
  std::printf("sent frames: %llu\n", static_cast<unsigned long long>(after.sentFrames));
  const auto onAirState = vtrpon::networkVideoState();
  std::printf("on air sent frames: %llu name='%s'\n", static_cast<unsigned long long>(onAirState.sentFrames),
              onAirState.outputs[0].name.toUtf8().constData());
  vtrpon::setPreviewNetworkVideoOutput(false, QString());
  vtrpon::applyNetworkVideoSettings({});
  api->destroy(context);
  if (failures == 0) std::printf("network-video-preview: all passed\n");
  return failures == 0 ? 0 : 1;
}
