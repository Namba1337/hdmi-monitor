#pragma once
#include "video.h"
#include <d3d11.h>
#include <d3d10.h>
#include <dxgi1_3.h>
#include "vs.h"
#include "ps.h"
#include "textps.h"
#include "sharpps.h"

class LockedFrame {
    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMF2DBuffer2> surface;
    bool locked{};
public:
    BYTE *data{}, *top{};
    DWORD length{};
    LONG pitch{};
    ~LockedFrame() {
        if (locked) {
            if (surface) surface->Unlock2D();
            else buffer->Unlock();
        }
    }
    HRESULT open(IMFSample* sample, const Layout& l) {
        DWORD n{};
        CHECK_HR(sample->GetBufferCount(&n));
        if (n == 1) CHECK_HR(sample->GetBufferByIndex(0, &buffer));
        else CHECK_HR(sample->ConvertToContiguousBuffer(&buffer));
        if (SUCCEEDED(buffer.As(&surface)) &&
            SUCCEEDED(surface->Lock2DSize(MF2DBuffer_LockFlags_Read, &top, &pitch, &data, &length))) {
            locked = true;
        } else {
            surface.Reset();
            CHECK_HR(buffer->Lock(&data, nullptr, &length));
            locked = true;
            pitch = l.stride;
            uint64_t offset = pitch < 0 ? -int64_t(pitch) * (l.h - 1) : 0;
            if (offset >= length) return MF_E_BUFFERTOOSMALL;
            top = data + size_t(offset);
        }
        if (!top || !data || !pitch) return E_UNEXPECTED;
        return S_OK;
    }
};

struct Plane {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    UINT bytes{}, height{};
    bool useUpdate{};
    HRESULT create(ID3D11Device* device, UINT w, UINT h, UINT channels, bool preferUpdate = false) {
        height = h;
        bytes = w * channels;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = w; desc.Height = h;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = channels == 1 ? DXGI_FORMAT_R8_UNORM :
                      channels == 2 ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.Usage = D3D11_USAGE_DEFAULT;
        useUpdate = preferUpdate && SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &texture));
        if (!useUpdate) {
            desc.Usage = D3D11_USAGE_DYNAMIC;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            CHECK_HR(device->CreateTexture2D(&desc, nullptr, &texture));
        }
        return device->CreateShaderResourceView(texture.Get(), nullptr, &view);
    }
    HRESULT upload(ID3D11DeviceContext* ctx, const LockedFrame& f, int64_t offset, LONG stride) {
        const int64_t end = offset + int64_t(stride) * (height - 1);
        if (std::abs(int64_t(stride)) < bytes || std::min(offset, end) < 0 ||
            std::max(offset, end) + bytes > f.length) return MF_E_BUFFERTOOSMALL;
        if (useUpdate) {
            // NV12 has a positive pitch. The driver takes its own copy before return.
            if (stride <= 0) return MF_E_INVALIDMEDIATYPE;
            ctx->UpdateSubresource(texture.Get(), 0, nullptr, f.data + size_t(offset), UINT(stride), 0);
            return S_OK;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CHECK_HR(ctx->Map(texture.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
        // A tightly packed plane can be copied without traversing rows individually.
        if (stride == LONG(bytes) && mapped.RowPitch == bytes) {
            memcpy(mapped.pData, f.data + size_t(offset), size_t(bytes) * height);
        } else {
            for (UINT y = 0; y < height; ++y, offset += stride)
                memcpy(static_cast<BYTE*>(mapped.pData) + y * mapped.RowPitch, f.data + size_t(offset), bytes);
        }
        ctx->Unmap(texture.Get(), 0);
        return S_OK;
    }
};

class Renderer {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11PixelShader> textPS, sharpPS;
    Filter filter = Filter::Original;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> params;
    Plane planes[3];
    ComPtr<ID3D11Texture2D> nv12Tex;
    ComPtr<ID3D11ShaderResourceView> nv12Views[2];
    bool dxgiActive{};
    bool dxgiCopyDisabled{};
    Layout layout{};
    View view{};
    bool portrait{};
    UINT portraitTurn{};
    double aspect{};
    HWND window{};
    UINT width{}, height{};
    bool ready{};

    HRESULT ensureNv12CopyTarget() {
        if (nv12Tex) return S_OK;
        if (dxgiCopyDisabled || warp || layout.format != Format::NV12 || (layout.w & 1) || (layout.h & 1))
            return E_NOTIMPL;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = layout.w;
        desc.Height = layout.h;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_NV12;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr = device->CreateTexture2D(&desc, nullptr, &nv12Tex);
        if (FAILED(hr)) { dxgiCopyDisabled = true; nv12Tex.Reset(); return hr; }
        D3D11_SHADER_RESOURCE_VIEW_DESC yDesc{};
        yDesc.Format = DXGI_FORMAT_R8_UNORM;
        yDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        yDesc.Texture2D.MipLevels = 1;
        hr = device->CreateShaderResourceView(nv12Tex.Get(), &yDesc, &nv12Views[0]);
        if (FAILED(hr)) { dxgiCopyDisabled = true; nv12Tex.Reset(); nv12Views[0].Reset(); return hr; }
        D3D11_SHADER_RESOURCE_VIEW_DESC uvDesc{};
        uvDesc.Format = DXGI_FORMAT_R8G8_UNORM;
        uvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        uvDesc.Texture2D.MipLevels = 1;
        hr = device->CreateShaderResourceView(nv12Tex.Get(), &uvDesc, &nv12Views[1]);
        if (FAILED(hr)) { dxgiCopyDisabled = true; nv12Tex.Reset(); nv12Views[0].Reset(); nv12Views[1].Reset(); return hr; }
        return S_OK;
    }

    HRESULT uploadDxgi(IMFSample* sample) {
        if (warp || layout.format != Format::NV12 || dxgiCopyDisabled) return E_NOTIMPL;
        DWORD n{};
        if (FAILED(sample->GetBufferCount(&n)) || n != 1) return E_NOTIMPL;
        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->GetBufferByIndex(0, &buffer)) || !buffer) return E_NOTIMPL;
        ComPtr<IMFDXGIBuffer> dxgi;
        if (FAILED(buffer.As(&dxgi)) || !dxgi) return E_NOTIMPL;
        ComPtr<ID3D11Texture2D> src;
        if (FAILED(dxgi->GetResource(IID_PPV_ARGS(&src))) || !src) return E_NOTIMPL;
        ComPtr<ID3D11Device> owner;
        src->GetDevice(&owner);
        if (owner.Get() != device.Get()) return E_NOTIMPL;
        D3D11_TEXTURE2D_DESC td{};
        src->GetDesc(&td);
        if (td.Format != DXGI_FORMAT_NV12 || td.Width < layout.w || td.Height < layout.h) return E_NOTIMPL;
        UINT sub = 0;
        if (FAILED(dxgi->GetSubresourceIndex(&sub))) return E_NOTIMPL;
        CHECK_HR(ensureNv12CopyTarget());
        // Copy only the visible frame; hardware decoders often align height to 16 px (e.g. 1088).
        const D3D11_BOX box{0, 0, 0, layout.w, layout.h, 1};
        ctx->CopySubresourceRegion(nv12Tex.Get(), 0, 0, 0, 0, src.Get(), sub, &box);
        dxgiActive = true;
        ready = true;
        return S_OK;
    }

    HRESULT init(HWND hwnd, bool software) {
        window = hwnd;
        D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        CHECK_HR(D3D11CreateDevice(nullptr, software ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE,
            nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels),
            D3D11_SDK_VERSION, &device, nullptr, &ctx));
        if (!software) {
            ComPtr<ID3D10Multithread> mt;
            if (SUCCEEDED(device.As(&mt)) && mt) mt->SetMultithreadProtected(TRUE);
        }
        ComPtr<IDXGIDevice1> dx;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        CHECK_HR(device.As(&dx));
        CHECK_HR(dx->SetMaximumFrameLatency(1));
        CHECK_HR(dx->GetAdapter(&adapter));
        CHECK_HR(adapter->GetParent(IID_PPV_ARGS(&factory)));
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.BufferCount = 2;
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        d.Scaling = DXGI_SCALING_STRETCH;
        CHECK_HR(factory->CreateSwapChainForHwnd(device.Get(), hwnd, &d, nullptr, nullptr, &chain));
        factory->MakeWindowAssociation(GetAncestor(hwnd, GA_ROOT), DXGI_MWA_NO_ALT_ENTER);
        CHECK_HR(device->CreateVertexShader(vertexCode, sizeof(vertexCode), nullptr, &vs));
        CHECK_HR(device->CreatePixelShader(pixelCode, sizeof(pixelCode), nullptr, &ps));
        // Optional. A device without this shader must still run the original viewer.
        if (!software) {
            device->CreatePixelShader(textCode, sizeof(textCode), nullptr, &textPS);
            device->CreatePixelShader(sharpCode, sizeof(sharpCode), nullptr, &sharpPS);
        }
        D3D11_SAMPLER_DESC s{};
        s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        s.ComparisonFunc = D3D11_COMPARISON_NEVER;
        return device->CreateSamplerState(&s, &sampler);
    }

    HRESULT resize() {
        RECT r{};
        GetClientRect(window, &r);
        if (!r.right || !r.bottom) return S_FALSE;
        if (target && UINT(r.right) == width && UINT(r.bottom) == height) return S_OK;
        width = r.right; height = r.bottom;
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        target.Reset();
        CHECK_HR(chain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0));
        ComPtr<ID3D11Texture2D> back;
        CHECK_HR(chain->GetBuffer(0, IID_PPV_ARGS(&back)));
        return device->CreateRenderTargetView(back.Get(), nullptr, &target);
    }
public:
    bool warp{};
    bool usingDxgi() const { return dxgiActive; }
    ID3D11Device* rawDevice() const { return !warp ? device.Get() : nullptr; }
    bool canSharpen() const { return textPS && sharpPS && layout.format==Format::NV12; }
    Filter currentFilter() const { return filter; }
    void setFilter(Filter next) { filter=canSharpen() ? next : Filter::Original; }
    void reset() {
        if (ctx) {
            ctx->ClearState();
            target.Reset(); chain.Reset();
            nv12Views[0].Reset(); nv12Views[1].Reset(); nv12Tex.Reset();
            ctx->Flush();
        }
        *this = Renderer{};
    }
    HRESULT initDevice(HWND hwnd) {
        reset();
        if (FAILED(init(hwnd, false))) {
            reset();
            warp = true;
            CHECK_HR(init(hwnd, true));
        }
        return S_OK;
    }
    HRESULT open(HWND hwnd, const Layout& l, View mode = View::Whole, bool vertical = false, UINT turn = 0) {
        CHECK_HR(initDevice(hwnd));
        view = mode;
        portrait = vertical;
        portraitTurn = turn;
        return configure(l);
    }
    HRESULT configure(const Layout& l) {
        layout = l;
        if (!canSharpen()) filter=Filter::Original;
        ready = false;
        dxgiActive = false;
        nv12Views[0].Reset(); nv12Views[1].Reset(); nv12Tex.Reset();
        for (auto& plane : planes) plane = {};
        const UINT w = l.w, h = l.h;
        if (l.format == Format::RGB32) CHECK_HR(planes[0].create(device.Get(), w, h, 4));
        else if (l.format == Format::YUY2 || l.format == Format::UYVY)
            CHECK_HR(planes[0].create(device.Get(), w / 2, h, 4));
        else if (l.format == Format::NV12) {
            CHECK_HR(planes[0].create(device.Get(), w, h, 1, !warp));
            CHECK_HR(planes[1].create(device.Get(), w / 2, h / 2, 2, !warp));
        } else {
            CHECK_HR(planes[0].create(device.Get(), w, h, 1));
            CHECK_HR(planes[1].create(device.Get(), w / 2, h / 2, 1));
            CHECK_HR(planes[2].create(device.Get(), w / 2, h / 2, 1));
        }
        return setView(view,portrait,portraitTurn);
    }
    // Change only shader constants. Keep the uploaded frame, decoder and swap chain.
    HRESULT setView(View mode, bool vertical, UINT turn = 0) {
        if (!device) return S_OK; // Window position may change while opening the source.
        const auto& l = layout;
        const UINT rotation = (vertical && mode==View::Desktop) ? turn : 0;
        const Region src = region(l,mode,vertical && !rotation);
        // 10:16 in 1920x1080 occupies 675 pixels. With an odd number of
        // padding columns, use the lower integer origin (622, not 622.5).
        const float left = .5f * (1.f-src.width);
        const float top = .5f * (1.f-src.height);
        const float shift = vertical && !rotation ? (std::floor(left*l.w+.0001f) / l.w - left) : 0.f;
        const float k = l.full ? 1.f : 255.f / 224;
        struct Params {
            float width; UINT format; float black, gain, r, gu, gv, b;
            float scaleX, scaleY, minX, minY;
            float maxX, maxY, shiftX;
            UINT rotation;
            float stepX, stepY, dimensions[2];
        };
        Params p{float(l.w), UINT(l.format), l.full ? 0.f : 16.f / 255, l.full ? 1.f : 255.f / 219,
            k * (l.bt709 ? 1.5748f : 1.402f), k * (l.bt709 ? -.18732f : -.34414f),
            k * (l.bt709 ? -.46812f : -.71414f), k * (l.bt709 ? 1.8556f : 1.772f),
            src.width, src.height,
            left + shift + .5f/l.w, top + .5f/l.h,
            1.f - left + shift - .5f/l.w, 1.f - top - .5f/l.h, shift, rotation,
            1.f/l.w, 1.f/l.h, {float(l.w),float(l.h)}};
        D3D11_BUFFER_DESC b{};
        b.ByteWidth = sizeof(p); b.BindFlags = D3D11_BIND_CONSTANT_BUFFER; b.Usage = D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA data{&p, 0, 0};
        ComPtr<ID3D11Buffer> next;
        CHECK_HR(device->CreateBuffer(&b, &data, &next));
        params.Swap(next);
        view = mode;
        portrait = vertical;
        portraitTurn = turn;
        aspect = rotation ? 1./src.aspect : src.aspect;
        return S_OK;
    }
    HRESULT upload(IMFSample* sample) {
        if (SUCCEEDED(uploadDxgi(sample))) return S_OK;
        dxgiActive = false;
        LockedFrame f;
        CHECK_HR(f.open(sample, layout));
        int64_t pos = int64_t(uintptr_t(f.top)) - int64_t(uintptr_t(f.data));
        const UINT uvStart = layout.bufH ? layout.bufH : layout.h;
        // Check the last UV row before replacing either plane of the current frame.
        if (layout.format == Format::NV12) {
            if (f.pitch <= 0 || f.pitch % 2) return MF_E_INVALIDMEDIATYPE;
            if (pos < 0 || f.pitch < LONG(layout.w) ||
                pos + int64_t(f.pitch) * (uvStart + layout.h / 2 - 1) + layout.w > f.length)
                return MF_E_BUFFERTOOSMALL;
        }
        CHECK_HR(planes[0].upload(ctx.Get(), f, pos, f.pitch));
        if (planes[1].texture) {
            if (f.pitch < 0 || f.pitch % 2) return MF_E_INVALIDMEDIATYPE;
            pos += int64_t(f.pitch) * uvStart;
            LONG stride = planes[2].texture ? f.pitch / 2 : f.pitch;
            CHECK_HR(planes[1].upload(ctx.Get(), f, pos, stride));
            pos += int64_t(stride) * (layout.h / 2);
            if (planes[2].texture) CHECK_HR(planes[2].upload(ctx.Get(), f, pos, stride));
        }
        ready = true;
        return S_OK;
    }
    HRESULT draw() {
        if (!ready) return S_FALSE;
        HRESULT hr = resize();
        if (hr != S_OK) return hr;
        RECT r = fit(width, height, aspect);
        // The opaque triangle already overwrites the entire viewport.
        if (r.left || r.top || r.right != LONG(width) || r.bottom != LONG(height)) {
            const float black[4]{0, 0, 0, 1};
            ctx->ClearRenderTargetView(target.Get(), black);
        }
        D3D11_VIEWPORT vp{float(r.left), float(r.top), float(r.right-r.left), float(r.bottom-r.top), 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, params.GetAddressOf());
        ctx->PSSetShader(filter==Filter::Sharp ? sharpPS.Get() :
                         filter==Filter::Text ? textPS.Get() : ps.Get(), nullptr, 0);
        ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());
        ctx->PSSetConstantBuffers(0, 1, params.GetAddressOf());
        ID3D11ShaderResourceView* views[]{
            dxgiActive ? nv12Views[0].Get() : planes[0].view.Get(),
            dxgiActive ? nv12Views[1].Get() : planes[1].view.Get(),
            dxgiActive ? nullptr : planes[2].view.Get()
        };
        ctx->PSSetShaderResources(0, 3, views);
        ctx->Draw(3, 0);
        return S_OK;
    }
    HRESULT present() {
        HRESULT hr = draw();
        if (hr != S_OK) return hr;
        hr = chain->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
        return hr == DXGI_ERROR_WAS_STILL_DRAWING ? S_FALSE : hr;
    }
#ifdef MONITOR_TEST
    friend struct Probe;
#endif
};
