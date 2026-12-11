// VidDeck 1.26: keystone of output 1's NDI output (D3D11):
// the frame is drawn through the homography; outside is black (fill) or
// transparent (key); off = the input is published as it is.
#include "keystone.h"
#include "output_keystone_d3d11.h"
#include "preview_output_d3d11.h"

#include <QImage>

#include <iostream>

using Microsoft::WRL::ComPtr;

namespace {
int failures = 0;
void check(bool condition, const char *message) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
  }
}

struct Target {
  ComPtr<ID3D11Texture2D> texture;
  ComPtr<ID3D11RenderTargetView> view;
};

Target makeTarget(ID3D11Device *device, UINT width, UINT height) {
  Target t;
  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = width;
  desc.Height = height;
  desc.MipLevels = desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  device->CreateTexture2D(&desc, nullptr, &t.texture);
  if (t.texture) device->CreateRenderTargetView(t.texture.Get(), nullptr, &t.view);
  return t;
}

// BGRA pixel of the texture behind a view.
std::array<unsigned char, 4> pixel(ID3D11Device *device, ID3D11DeviceContext *context,
                                   ID3D11RenderTargetView *view, UINT x, UINT y) {
  ComPtr<ID3D11Resource> resource;
  view->GetResource(&resource);
  ComPtr<ID3D11Texture2D> texture;
  resource.As(&texture);
  D3D11_TEXTURE2D_DESC desc{};
  texture->GetDesc(&desc);
  desc.Usage = D3D11_USAGE_STAGING;
  desc.BindFlags = 0;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  ComPtr<ID3D11Texture2D> staging;
  device->CreateTexture2D(&desc, nullptr, &staging);
  context->CopyResource(staging.Get(), texture.Get());
  D3D11_MAPPED_SUBRESOURCE map{};
  std::array<unsigned char, 4> result{};
  if (SUCCEEDED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) {
    const auto *row = static_cast<const unsigned char *>(map.pData) + size_t(y) * map.RowPitch;
    for (int i = 0; i < 4; ++i) result[size_t(i)] = row[size_t(x) * 4 + size_t(i)];
    context->Unmap(staging.Get(), 0);
  }
  return result;
}
// VidDeck 1.38.0: the preview output draws the overlay (premultiplied)
// over a copy of the frame, uploads only the changed part, and leaves the
// frame itself untouched.
void verifyPreviewOverlay(ID3D11Device *device, ID3D11DeviceContext *context) {
  const UINT width = 64, height = 36;
  Target frame = makeTarget(device, width, height);
  const float blue[4] = {0.0F, 0.0F, 1.0F, 1.0F};
  context->ClearRenderTargetView(frame.view.Get(), blue);
  vtrpon::PreviewOutputCompositor compositor;
  auto &store = vtrpon::previewOverlayStore(0);
  check(compositor.apply(frame.view.Get(), 0) == frame.view.Get(), "preview: no overlay -> frame itself");
  {
    std::lock_guard lock(store.mutex);
    store.image = QImage(int(width), int(height), QImage::Format_ARGB32_Premultiplied);
    store.image.fill(Qt::transparent);
    for (int y = 0; y < 9; ++y)
      for (int x = 0; x < 16; ++x) store.image.setPixel(x, y, qRgba(255, 255, 255, 255));
    for (int y = 20; y < 36; ++y)
      for (int x = 0; x < 64; ++x) store.image.setPixel(x, y, qRgba(0, 0, 0, 77));  // 30 % black
    store.dirty = store.image.rect();
    store.present = true;
  }
  ID3D11RenderTargetView *out = compositor.apply(frame.view.Get(), 0);
  check(out && out != frame.view.Get(), "preview: overlay drawn into a copy");
  if (out) {
    const auto white = pixel(device, context, out, 2, 2);
    check(white[0] > 250 && white[1] > 250 && white[2] > 250, "preview: opaque overlay pixel");
    const auto clear = pixel(device, context, out, 40, 10);
    check(clear[0] > 250 && clear[1] < 5 && clear[2] < 5, "preview: transparent overlay keeps the picture");
    const auto dim = pixel(device, context, out, 40, 30);
    check(dim[0] > 170 && dim[0] < 185 && dim[2] < 5, "preview: 30 % black box");
  }
  const auto source = pixel(device, context, frame.view.Get(), 2, 2);
  check(source[0] > 250 && source[2] < 5, "preview: the frame itself is untouched");
  {
    std::lock_guard lock(store.mutex);
    store.image.setPixel(50, 5, qRgba(255, 255, 255, 255));
    store.dirty = QRect(50, 5, 1, 1);
  }
  out = compositor.apply(frame.view.Get(), 0);
  if (out) {
    const auto changed = pixel(device, context, out, 50, 5);
    check(changed[1] > 250, "preview: changed part uploaded");
  }
  {
    // GUI painting: the frame still gets the last overlay, without waiting.
    std::lock_guard lock(store.mutex);
    out = compositor.apply(frame.view.Get(), 0);
    check(out && out != frame.view.Get(), "preview: busy overlay keeps the last one");
  }
  {
    std::lock_guard lock(store.mutex);
    store.present = false;
    store.image = QImage();
  }
  check(compositor.apply(frame.view.Get(), 0) == frame.view.Get(), "preview: overlay removed");
}
} // namespace

int main() {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                 D3D11_SDK_VERSION, &device, nullptr, &context);
  if (FAILED(hr))
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                           &device, nullptr, &context);
  if (FAILED(hr)) {
    std::cout << "SKIP: no Direct3D 11 device\n";
    return 0;
  }
  const UINT width = 1280, height = 720;
  Target fill = makeTarget(device.Get(), width, height);
  Target key = makeTarget(device.Get(), width, height);
  check(fill.view && key.view, "targets");
  const float white[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  context->ClearRenderTargetView(fill.view.Get(), white);
  context->ClearRenderTargetView(key.view.Get(), white);

  vtrpon::ExtraOutputKeystone keystone;
  check(keystone.apply(fill.view.Get(), 0) == fill.view.Get(), "off: the input is published");

  // Picture shrunk into the middle half.
  vtrpon::KeystoneCorners corners;
  corners.topLeft = {0.25, 0.25};
  corners.topRight = {0.75, 0.25};
  corners.bottomRight = {0.75, 0.75};
  corners.bottomLeft = {0.25, 0.75};
  keystone.set(vtrpon::keystoneOutputToSource(corners), true);
  ID3D11RenderTargetView *outFill = keystone.apply(fill.view.Get(), 0);
  ID3D11RenderTargetView *outKey = keystone.apply(key.view.Get(), 1);
  check(outFill && outFill != fill.view.Get(), "on: a keystoned copy");
  check(outKey && outKey != key.view.Get() && outKey != outFill, "key has its own copy");
  if (outFill && outKey) {
    const auto centre = pixel(device.Get(), context.Get(), outFill, width / 2, height / 2);
    const auto corner = pixel(device.Get(), context.Get(), outFill, 3, 3);
    const auto keyCorner = pixel(device.Get(), context.Get(), outKey, 3, 3);
    const auto keyCentre = pixel(device.Get(), context.Get(), outKey, width / 2, height / 2);
    check(centre[0] > 240 && centre[1] > 240 && centre[2] > 240, "centre: picture");
    check(corner[0] < 10 && corner[1] < 10 && corner[2] < 10 && corner[3] > 245, "outside: opaque black fill");
    check(keyCorner[3] < 10, "outside: transparent key");
    check(keyCentre[3] > 245, "key centre: opaque");
  }
  // Crosshatch while adjusting: lines on black.
  keystone.setCrosshatch(true);
  outFill = keystone.apply(fill.view.Get(), 0);
  if (outFill) {
    int lit = 0, dark = 0;
    for (UINT x = width / 4 + 8; x < width * 3 / 4 - 8; x += 1) {
      const auto p = pixel(device.Get(), context.Get(), outFill, x, height / 2 + 37);
      (p[1] > 100 ? lit : dark) += 1;
      if (x > width / 4 + 200) break; // a few grid columns are enough
    }
    check(lit > 0 && dark > lit, "crosshatch drawn");
  }
  keystone.setCrosshatch(false);
  keystone.set(vtrpon::keystoneOutputToSource(vtrpon::KeystoneCorners{}), false);
  check(keystone.apply(fill.view.Get(), 0) == fill.view.Get(), "off again: the input");
  // GPU cost of one output's keystone (fill + key) at 1080p, measured with
  // timestamp queries (information only).
  {
    Target big = makeTarget(device.Get(), 1920, 1080);
    Target bigKey = makeTarget(device.Get(), 1920, 1080);
    vtrpon::ExtraOutputKeystone timed;
    timed.set(vtrpon::keystoneOutputToSource(corners), true);
    (void)timed.apply(big.view.Get(), 0);
    (void)timed.apply(bigKey.view.Get(), 1);
    D3D11_QUERY_DESC disjointDesc{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    D3D11_QUERY_DESC stampDesc{D3D11_QUERY_TIMESTAMP, 0};
    ComPtr<ID3D11Query> disjoint, begin, end;
    device->CreateQuery(&disjointDesc, &disjoint);
    device->CreateQuery(&stampDesc, &begin);
    device->CreateQuery(&stampDesc, &end);
    const int frames = 120;
    context->Begin(disjoint.Get());
    context->End(begin.Get());
    for (int i = 0; i < frames; ++i) {
      (void)timed.apply(big.view.Get(), 0);
      (void)timed.apply(bigKey.view.Get(), 1);
    }
    context->End(end.Get());
    context->End(disjoint.Get());
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT info{};
    while (context->GetData(disjoint.Get(), &info, sizeof(info), 0) == S_FALSE) {}
    UINT64 t0 = 0, t1 = 0;
    while (context->GetData(begin.Get(), &t0, sizeof(t0), 0) == S_FALSE) {}
    while (context->GetData(end.Get(), &t1, sizeof(t1), 0) == S_FALSE) {}
    if (!info.Disjoint && info.Frequency) {
      const double ms = double(t1 - t0) * 1000.0 / double(info.Frequency) / frames;
      std::cout << "keystone 1080p fill+key: " << ms << " ms GPU per frame" << std::endl;
    }
  }
  verifyPreviewOverlay(device.Get(), context.Get());
  if (failures == 0) std::cout << "output-keystone: all passed\n";
  return failures == 0 ? 0 : 1;
}
