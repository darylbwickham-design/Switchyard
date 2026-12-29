#include "sprite_gpu.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

namespace sy {
using Microsoft::WRL::ComPtr;
namespace {

constexpr char shader[] = R"hlsl(
cbuffer Layout : register(b0) { float4 rectangle; }
Texture2D<float4> image : register(t0);
SamplerState nearestClamp : register(s0);
struct Vertex {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};
Vertex quad(uint vertex : SV_VertexID) {
    Vertex v;
    v.uv = float2(vertex & 1, (vertex >> 1) & 1);
    v.position = float4(lerp(rectangle.xy, rectangle.zw, v.uv), 0, 1);
    return v;
}
float4 sprite(Vertex v) : SV_Target {
    return image.Sample(nearestClamp, v.uv);
}
// Source-over blending accumulates premultiplied colour. Keep it in a
// floating-point intermediate so faint edges survive a round trip to ARGB.
float4 resolve(Vertex v) : SV_Target {
    float4 c = image.Load(int3(int2(v.position.xy), 0));
    if (c.a <= 0) return 0;
    return float4(c.rgb / c.a, c.a);
}
)hlsl";

bool fail(std::string& error, std::string what) {
    error = std::move(what);
    return false;
}
bool checked(HRESULT status, const char* what, std::string& error) {
    if (SUCCEEDED(status)) return true;
    char code[24]{};
    std::snprintf(code, sizeof(code), " (0x%08lX)", static_cast<unsigned long>(status));
    return fail(error, std::string(what) + code);
}
bool compile(const char* entry, const char* target, ComPtr<ID3DBlob>& code, std::string& error) {
    ComPtr<ID3DBlob> diagnostics;
    auto hr = D3DCompile(shader, sizeof(shader) - 1, "switchyard_sprite", nullptr, nullptr,
                         entry, target, D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
                         0, &code, &diagnostics);
    if (SUCCEEDED(hr)) return true;
    checked(hr, "Cannot compile sprite shaders", error);
    if (diagnostics) error += std::string("\n") + static_cast<const char*>(diagnostics->GetBufferPointer());
    return false;
}

D3D11_TEXTURE2D_DESC texture_desc(UINT width, UINT height, DXGI_FORMAT format, UINT bind) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width = width;
    d.Height = height;
    d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = format;
    d.BindFlags = bind;
    return d;
}
struct Rectangle {
    float left, top, right, bottom;
};
static_assert(sizeof(Rectangle) == 16);

bool valid_size(int width, int height) noexcept {
    return width > 0 && height > 0 && width <= 4096 && height <= 4096;
}
} // namespace

struct GpuSprite::Resource {
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11Device> owner;
};

struct SpriteGpu::State {
    int width{}, height{};
    bool warp{}, rendered{};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> intermediate, output, staging;
    ComPtr<ID3D11RenderTargetView> composite_target, output_target;
    ComPtr<ID3D11ShaderResourceView> accumulated;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> sprite, resolve;
    ComPtr<ID3D11Buffer> layout;
    ComPtr<ID3D11SamplerState> nearest;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> rasterizer;

    bool initialize(int w, int h, bool software, std::string& error) {
        width = w;
        height = h;
        warp = software;
        constexpr D3D_FEATURE_LEVEL levels[]{
            D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
        };
        auto driver = warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
        auto hr = D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels, UINT(std::size(levels)), D3D11_SDK_VERSION, &device, nullptr, &context);
        if (!checked(hr, "D3D11 device creation failed", error)) return false;

        auto hdr = texture_desc(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT,
                                D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
        auto rgb = texture_desc(w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET);
        if (!checked(device->CreateTexture2D(&hdr, nullptr, &intermediate), "Blend surface", error) ||
            !checked(device->CreateRenderTargetView(intermediate.Get(), nullptr, &composite_target), "Blend target", error) ||
            !checked(device->CreateShaderResourceView(intermediate.Get(), nullptr, &accumulated), "Resolve input", error) ||
            !checked(device->CreateTexture2D(&rgb, nullptr, &output), "Output surface", error) ||
            !checked(device->CreateRenderTargetView(output.Get(), nullptr, &output_target), "Output target", error))
            return false;
        rgb.Usage = D3D11_USAGE_STAGING;
        rgb.BindFlags = 0;
        rgb.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (!checked(device->CreateTexture2D(&rgb, nullptr, &staging), "Readback surface", error)) return false;

        ComPtr<ID3DBlob> vs, ps, post;
        if (!compile("quad", "vs_4_0", vs, error) || !compile("sprite", "ps_4_0", ps, error) ||
            !compile("resolve", "ps_4_0", post, error)) return false;
        if (!checked(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vertex),
                     "Sprite vertex shader", error) ||
            !checked(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &sprite),
                     "Sprite fragment shader", error) ||
            !checked(device->CreatePixelShader(post->GetBufferPointer(), post->GetBufferSize(), nullptr, &resolve),
                     "Output conversion shader", error)) return false;

        D3D11_BUFFER_DESC constants{};
        constants.ByteWidth = sizeof(Rectangle);
        constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (!checked(device->CreateBuffer(&constants, nullptr, &layout), "Sprite constants", error)) return false;
        D3D11_SAMPLER_DESC sample{};
        sample.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sample.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sample.MaxAnisotropy = 1;
        if (!checked(device->CreateSamplerState(&sample, &nearest), "Pixel sampler", error)) return false;
        D3D11_BLEND_DESC blend_desc{};
        auto& rt = blend_desc.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (!checked(device->CreateBlendState(&blend_desc, &blend), "Straight alpha blend", error)) return false;
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        raster.ScissorEnable = TRUE;
        return checked(device->CreateRasterizerState(&raster, &rasterizer), "Rasterizer", error);
    }
    void viewport(GpuRect box) const {
        D3D11_VIEWPORT bounds{float(box.x), float(box.y), float(box.width), float(box.height), 0.f, 1.f};
        D3D11_RECT clip{box.x, box.y, box.x + box.width, box.y + box.height};
        context->RSSetViewports(1, &bounds);
        context->RSSetScissorRects(1, &clip);
    }
    void draw(const Rectangle& r, ID3D11ShaderResourceView* texture) const {
        context->UpdateSubresource(layout.Get(), 0, nullptr, &r, 0, 0);
        context->PSSetShaderResources(0, 1, &texture);
        context->Draw(4, 0);
    }
};

SpriteGpu::SpriteGpu() = default;
SpriteGpu::~SpriteGpu() = default;
SpriteGpu::SpriteGpu(SpriteGpu&&) noexcept = default;
SpriteGpu& SpriteGpu::operator=(SpriteGpu&&) noexcept = default;
bool SpriteGpu::is_warp() const noexcept { return state_ && state_->warp; }
bool SpriteGpu::initialize(int width, int height, GpuBackend backend, std::string& error) {
    error.clear();
    if (!valid_size(width, height)) return fail(error, "Use a viewport between 1 and 4096 pixels per axis.");
    auto next = std::make_unique<State>();
    if (!next->initialize(width, height, backend == GpuBackend::warp, error)) {
        if (backend != GpuBackend::automatic) return false;
        next = std::make_unique<State>();
        if (!next->initialize(width, height, true, error)) return false;
        error.clear();
    }
    state_ = std::move(next);
    return true;
}
bool SpriteGpu::upload(const SpriteFrame& frame, GpuSprite& target, std::string& error) {
    error.clear();
    if (!state_) return fail(error, "Initialize the sprite device before upload.");
    if (!valid_size(frame.width, frame.height) || std::size_t(frame.width) * frame.height != frame.pixels.size())
        return fail(error, "Invalid sprite frame dimensions or pixel count.");
    auto next = std::make_shared<GpuSprite::Resource>();
    next->owner = state_->device;
    auto desc = texture_desc(frame.width, frame.height, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE);
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    D3D11_SUBRESOURCE_DATA pixels{frame.pixels.data(), UINT(frame.width) * 4u, 0};
    ComPtr<ID3D11Texture2D> texture;
    if (!checked(state_->device->CreateTexture2D(&desc, &pixels, &texture), "Upload texture", error) ||
        !checked(state_->device->CreateShaderResourceView(texture.Get(), nullptr, &next->view), "Texture view", error))
        return false;
    target.resource_ = std::move(next);
    return true;
}
bool SpriteGpu::compose(GpuRect area, std::uint32_t background,
                        std::span<const GpuDraw> draws, std::string& error) {
    error.clear();
    if (!state_) return fail(error, "Initialize the sprite device before drawing.");
    auto& s = *state_;
    if (!valid_size(area.width, area.height) || area.x < 0 || area.y < 0 ||
        area.x > s.width - area.width || area.y > s.height - area.height)
        return fail(error, "The viewport must be contained in the surface.");
    for (const auto& cmd : draws) {
        const auto& texture = cmd.texture.resource_;
        if (!texture || texture->owner.Get() != s.device.Get())
            return fail(error, "Missing sprite texture or texture belongs to a different device.");
        if (cmd.destination.width <= 0 || cmd.destination.height <= 0)
            return fail(error, "Sprite rectangles must have positive dimensions.");
    }
    auto* c = s.context.Get();
    float alpha = float(background >> 24) / 255.f;
    const float rgba[]{float((background >> 16) & 255) / 255.f * alpha,
                       float((background >> 8) & 255) / 255.f * alpha,
                       float(background & 255) / 255.f * alpha, alpha};
    c->ClearRenderTargetView(s.composite_target.Get(), rgba);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    c->VSSetShader(s.vertex.Get(), nullptr, 0);
    c->VSSetConstantBuffers(0, 1, s.layout.GetAddressOf());
    c->PSSetSamplers(0, 1, s.nearest.GetAddressOf());
    c->RSSetState(s.rasterizer.Get());
    s.viewport(area);
    c->OMSetRenderTargets(1, s.composite_target.GetAddressOf(), nullptr);
    c->OMSetBlendState(s.blend.Get(), nullptr, 0xffffffffu);
    c->PSSetShader(s.sprite.Get(), nullptr, 0);
    for (const auto& cmd : draws) {
        const auto& d = cmd.destination;
        const double right = double(d.x) + d.width, bottom = double(d.y) + d.height;
        if (d.x >= area.width || d.y >= area.height || right <= 0 || bottom <= 0) continue;
        auto nx = [&](double x) { return float(2. * x / area.width - 1.); };
        auto ny = [&](double y) { return float(1. - 2. * y / area.height); };
        s.draw({nx(d.x), ny(d.y), nx(right), ny(bottom)}, cmd.texture.resource_->view.Get());
    }
    s.viewport({0, 0, s.width, s.height});
    c->OMSetRenderTargets(1, s.output_target.GetAddressOf(), nullptr);
    c->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
    c->PSSetShader(s.resolve.Get(), nullptr, 0);
    s.draw({-1.f, 1.f, 1.f, -1.f}, s.accumulated.Get());
    ID3D11ShaderResourceView* empty{};
    c->PSSetShaderResources(0, 1, &empty);
    c->OMSetRenderTargets(0, nullptr, nullptr);
    s.rendered = checked(s.device->GetDeviceRemovedReason(), "D3D11 rendering failed", error);
    return s.rendered;
}

bool SpriteGpu::readback(std::vector<std::uint32_t>& result, std::string& error) {
    error.clear();
    if (!state_ || !state_->rendered) return fail(error, "Compose a frame before reading it back.");
    auto& s = *state_;
    std::vector<std::uint32_t> pixels(std::size_t(s.width) * s.height);
    s.context->CopyResource(s.staging.Get(), s.output.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    auto hr = s.context->Map(s.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (!checked(hr, "D3D11 readback failed", error)) return false;
    auto* bytes = static_cast<const unsigned char*>(mapped.pData);
    for (int y = 0; y < s.height; ++y)
        std::memcpy(pixels.data() + y * s.width, bytes + std::size_t(y) * mapped.RowPitch, s.width * 4u);
    s.context->Unmap(s.staging.Get(), 0);
    result.swap(pixels);
    return true;
}
} // namespace sy
