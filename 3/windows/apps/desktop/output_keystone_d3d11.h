#pragma once
// VidDeck 1.26: keystone of output 1's NDI output (Direct3D 11).
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <array>
#include <cstring>
#include <mutex>

namespace vtrpon {
using Microsoft::WRL::ComPtr;

// VidDeck 1.26: keystone of the NDI program output (its own
// corners, not the fullscreen one). The finished frame and its key are drawn
// through the homography into textures the outputs read instead. r0.w = the
// value outside the picture (1: black fill, 0: transparent key).
constexpr const char *kOutputKeystoneShader = R"(
cbuffer Keystone : register(b0) { float4 r0; float4 r1; float4 r2; };
Texture2D source : register(t0);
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
float crosshatch(float2 uv)
{
    float2 g = uv * float2(16.0, 9.0);
    float2 f = abs(g - round(g));
    float on = (f.x < 0.014 || f.y < 0.014) ? 1.0 : 0.0;
    float2 c = abs(uv - 0.5);
    if (c.x < 0.0012 || c.y < 0.0021) on = 1.0;
    float d = length((uv - 0.5) * float2(16.0 / 9.0, 1.0));
    if (abs(d - 0.45) < 0.0022 || abs(d - 0.15) < 0.0022) on = 1.0;
    return on;
}
float4 ps_main(VsOut i) : SV_TARGET
{
    float3 p = float3(i.uv, 1.0);
    float w = dot(r2.xyz, p);
    float2 uv = float2(dot(r0.xyz, p), dot(r1.xyz, p)) / w;
    if (w <= 0.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0)
        return float4(0.0, 0.0, 0.0, r0.w);
    if (r2.w > 0.5) {
        float on = crosshatch(uv);
        return float4(on, on, on, 1.0);
    }
    return source.Sample(linearSampler, uv);
}
)";

class ExtraOutputKeystone final {
public:
    void set(const std::array<float, 9> &homography, bool enabled)
    {
        std::scoped_lock lock(mutex_);
        homography_ = homography;
        enabled_ = enabled;
    }
    void setCrosshatch(bool enabled)
    {
        std::scoped_lock lock(mutex_);
        crosshatch_ = enabled;
    }
    // The view to publish for slot 0 (fill) / 1 (key): a keystoned copy, or
    // the input itself when the keystone is off or cannot be drawn.
    ID3D11RenderTargetView *apply(ID3D11RenderTargetView *input, int slot)
    {
        std::array<float, 12> rows{};
        {
            std::scoped_lock lock(mutex_);
            if (!input || !(enabled_ || crosshatch_)) return input;
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) rows[size_t(r * 4 + c)] = homography_[size_t(r * 3 + c)];
            rows[3] = slot == 0 ? 1.0F : 0.0F;
            rows[11] = crosshatch_ ? 1.0F : 0.0F;
        }
        ComPtr<ID3D11Resource> resource;
        input->GetResource(&resource);
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(resource.As(&texture))) return input;
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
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
        if (!ensure(device.Get(), desc, slot)) return input;
        Slot &s = slots_[size_t(slot)];
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        context->CopySubresourceRegion(s.copy.Get(), 0, 0, 0, 0, texture.Get(), subresource, nullptr);
        context->UpdateSubresource(constants_.Get(), 0, nullptr, rows.data(), 0, 0);
        D3D11_VIEWPORT viewport{0.0F, 0.0F, float(desc.Width), float(desc.Height), 0.0F, 1.0F};
        ID3D11RenderTargetView *targets[] = {s.outputView.Get()};
        context->OMSetRenderTargets(1, targets, nullptr);
        context->RSSetViewports(1, &viewport);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->IASetInputLayout(nullptr);
        context->VSSetShader(vs_.Get(), nullptr, 0);
        context->PSSetShader(ps_.Get(), nullptr, 0);
        ID3D11Buffer *constants[] = {constants_.Get()};
        context->PSSetConstantBuffers(0, 1, constants);
        ID3D11ShaderResourceView *sources[] = {s.copyView.Get()};
        context->PSSetShaderResources(0, 1, sources);
        ID3D11SamplerState *samplers[] = {sampler_.Get()};
        context->PSSetSamplers(0, 1, samplers);
        context->Draw(3, 0);
        ID3D11ShaderResourceView *none[] = {nullptr};
        context->PSSetShaderResources(0, 1, none);
        context->OMSetRenderTargets(0, nullptr, nullptr);
        return s.outputView.Get();
    }

private:
    static bool compile(const char *entry, const char *target, ComPtr<ID3DBlob> &code)
    {
        ComPtr<ID3DBlob> errors;
        return SUCCEEDED(D3DCompile(kOutputKeystoneShader, std::strlen(kOutputKeystoneShader),
                                    "viddeck-output-keystone", nullptr, nullptr, entry, target,
                                    D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors));
    }
    struct Slot {
        ComPtr<ID3D11Texture2D> copy, output;
        ComPtr<ID3D11ShaderResourceView> copyView;
        ComPtr<ID3D11RenderTargetView> outputView;
        UINT width = 0, height = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    };
    bool ensure(ID3D11Device *device, const D3D11_TEXTURE2D_DESC &source, int slot)
    {
        if (device != device_.Get()) {
            device_ = device;
            vs_.Reset(); ps_.Reset(); sampler_.Reset(); constants_.Reset();
            slots_ = {};
            failed_ = false;
        }
        if (failed_) return false;
        if (!vs_) {
            failed_ = true; // cleared on success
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
            D3D11_BUFFER_DESC constantsDesc = {};
            constantsDesc.ByteWidth = 48;
            constantsDesc.Usage = D3D11_USAGE_DEFAULT;
            constantsDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            if (FAILED(device->CreateBuffer(&constantsDesc, nullptr, &constants_))) return false;
            failed_ = false;
        }
        Slot &s = slots_[size_t(slot)];
        if (s.output && s.width == source.Width && s.height == source.Height && s.format == source.Format) return true;
        s = Slot{};
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = source.Width;
        desc.Height = source.Height;
        desc.MipLevels = desc.ArraySize = 1;
        desc.Format = source.Format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &s.copy))
            || FAILED(device->CreateShaderResourceView(s.copy.Get(), nullptr, &s.copyView))) return false;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &s.output))
            || FAILED(device->CreateRenderTargetView(s.output.Get(), nullptr, &s.outputView))) return false;
        s.width = source.Width;
        s.height = source.Height;
        s.format = source.Format;
        return true;
    }

    std::mutex mutex_;
    std::array<float, 9> homography_{1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool enabled_ = false;
    bool crosshatch_ = false;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11Buffer> constants_;
    std::array<Slot, 2> slots_;
    bool failed_ = false;
};

} // namespace vtrpon
