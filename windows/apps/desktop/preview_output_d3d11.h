#pragma once
// VidDeck 1.38.0: the preview output (ON AIR picture + counters / guides)
// for screens and NDI. Draws the overlay painted by PreviewOutputController
// (premultiplied BGRA, any size) over a copy of the finished OUT 1 frame on
// the compositor's draw thread, so the output keeps OUT 1's frame rate.
#include "preview_output.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <array>
#include <cstring>

namespace vtrpon {

constexpr const char *kPreviewOverlayShader = R"(
Texture2D overlay : register(t0);
SamplerState linearSampler : register(s0);
struct VsOut { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
VsOut vs_main(uint id : SV_VertexID)
{
    VsOut o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t;
    o.position = float4(t.x * 2.0 - 1.0, 1.0 - t.y * 2.0, 0.0, 1.0);
    return o;
}
float4 ps_main(VsOut i) : SV_TARGET { return overlay.Sample(linearSampler, i.uv); }
)";

class PreviewOutputCompositor final {
public:
    // The view to show for the variant (0: counters, 1: counters + guides):
    // a copy of the input with the overlay drawn on it, or the input itself
    // when there is nothing to draw or it cannot be drawn.
    ID3D11RenderTargetView *apply(ID3D11RenderTargetView *input, int variant)
    {
        if (!input || variant < 0 || variant > 1) return input;
        Variant &v = variants_[size_t(variant)];
        ComPtr<ID3D11Resource> resource;
        input->GetResource(&resource);
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(resource.As(&texture))) return input;
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) return input;
        UINT subresource = 0;
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        input->GetDesc(&view);
        if (view.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2DARRAY && view.Texture2DArray.ArraySize == 1)
            subresource = D3D11CalcSubresource(view.Texture2DArray.MipSlice, view.Texture2DArray.FirstArraySlice,
                                               desc.MipLevels);
        else if (view.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D)
            subresource = D3D11CalcSubresource(view.Texture2D.MipSlice, 0, desc.MipLevels);
        else
            return input;
        ComPtr<ID3D11Device> device;
        texture->GetDevice(&device);
        if (!ensureShared(device.Get())) return input;
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);

        // Upload only what changed since the last frame read the overlay.
        const PreviewOverlayRead read = readPreviewOutputOverlay(variant,
            [&](const QImage &image, const QRect &dirty) {
                if (!ensureVariant(v, desc, image.width(), image.height())) return;
                const QRect region = v.needsFull ? image.rect() : dirty.intersected(image.rect());
                if (!region.isEmpty()) {
                    D3D11_BOX box{UINT(region.left()), UINT(region.top()), 0,
                                  UINT(region.right() + 1), UINT(region.bottom() + 1), 1};
                    context->UpdateSubresource(v.overlay.Get(), 0, &box,
                                               image.constScanLine(region.top()) + region.left() * 4,
                                               UINT(image.bytesPerLine()), 0);
                }
                v.needsFull = false;
                v.ready = true;
            });
        if (read == PreviewOverlayRead::Absent) {
            v.ready = false;
            v.needsFull = true;
            return input;
        }
        if (!v.ready || v.width != desc.Width || v.height != desc.Height) return input;

        context->CopySubresourceRegion(v.output.Get(), 0, 0, 0, 0, texture.Get(), subresource, nullptr);
        D3D11_VIEWPORT viewport{0.0F, 0.0F, float(desc.Width), float(desc.Height), 0.0F, 1.0F};
        ID3D11RenderTargetView *targets[] = {v.outputView.Get()};
        context->OMSetRenderTargets(1, targets, nullptr);
        context->RSSetViewports(1, &viewport);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->IASetInputLayout(nullptr);
        context->VSSetShader(vs_.Get(), nullptr, 0);
        context->PSSetShader(ps_.Get(), nullptr, 0);
        ID3D11ShaderResourceView *sources[] = {v.overlayView.Get()};
        context->PSSetShaderResources(0, 1, sources);
        ID3D11SamplerState *samplers[] = {sampler_.Get()};
        context->PSSetSamplers(0, 1, samplers);
        const float factor[4] = {0, 0, 0, 0};
        context->OMSetBlendState(blend_.Get(), factor, 0xffffffff);
        context->Draw(3, 0);
        context->OMSetBlendState(nullptr, factor, 0xffffffff);
        ID3D11ShaderResourceView *none[] = {nullptr};
        context->PSSetShaderResources(0, 1, none);
        context->OMSetRenderTargets(0, nullptr, nullptr);
        return v.outputView.Get();
    }

private:
    struct Variant {
        ComPtr<ID3D11Texture2D> output, overlay;
        ComPtr<ID3D11RenderTargetView> outputView;
        ComPtr<ID3D11ShaderResourceView> overlayView;
        UINT width = 0, height = 0, overlayWidth = 0, overlayHeight = 0;
        bool needsFull = true, ready = false;
    };

    static bool compile(const char *entry, const char *target, ComPtr<ID3DBlob> &code)
    {
        ComPtr<ID3DBlob> errors;
        return SUCCEEDED(D3DCompile(kPreviewOverlayShader, std::strlen(kPreviewOverlayShader),
                                    "viddeck-preview-overlay", nullptr, nullptr, entry, target,
                                    D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors));
    }

    bool ensureShared(ID3D11Device *device)
    {
        if (device != device_.Get()) {
            device_ = device;
            vs_.Reset(); ps_.Reset(); sampler_.Reset(); blend_.Reset();
            variants_ = {};
            failed_ = false;
        }
        if (failed_) return false;
        if (vs_) return true;
        failed_ = true;  // cleared on success
        ComPtr<ID3DBlob> vsCode, psCode;
        if (!compile("vs_main", "vs_4_0", vsCode) || !compile("ps_main", "ps_4_0", psCode)) return false;
        if (FAILED(device->CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, &vs_))
            || FAILED(device->CreatePixelShader(psCode->GetBufferPointer(), psCode->GetBufferSize(), nullptr, &ps_)))
            return false;
        D3D11_SAMPLER_DESC samplerDesc = {};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&samplerDesc, &sampler_))) return false;
        // Premultiplied overlay over the picture.
        D3D11_BLEND_DESC blendDesc = {};
        auto &rt = blendDesc.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_ONE;
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ZERO;
        rt.DestBlendAlpha = D3D11_BLEND_ONE;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(device->CreateBlendState(&blendDesc, &blend_))) return false;
        failed_ = false;
        return true;
    }

    bool ensureVariant(Variant &v, const D3D11_TEXTURE2D_DESC &source, int overlayWidth, int overlayHeight)
    {
        if (v.output && v.width == source.Width && v.height == source.Height
            && v.overlayWidth == UINT(overlayWidth) && v.overlayHeight == UINT(overlayHeight))
            return true;
        v = Variant{};
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = source.Width;
        desc.Height = source.Height;
        desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device_->CreateTexture2D(&desc, nullptr, &v.output))
            || FAILED(device_->CreateRenderTargetView(v.output.Get(), nullptr, &v.outputView))) return false;
        desc.Width = UINT(overlayWidth);
        desc.Height = UINT(overlayHeight);
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device_->CreateTexture2D(&desc, nullptr, &v.overlay))
            || FAILED(device_->CreateShaderResourceView(v.overlay.Get(), nullptr, &v.overlayView))) {
            v = Variant{};
            return false;
        }
        v.width = source.Width;
        v.height = source.Height;
        v.overlayWidth = UINT(overlayWidth);
        v.overlayHeight = UINT(overlayHeight);
        return true;
    }

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11BlendState> blend_;
    std::array<Variant, 2> variants_;
    bool failed_ = false;
};

} // namespace vtrpon
