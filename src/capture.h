#pragma once
#include "video.h"
#include <d3d11.h>
#include <mftransform.h>
#include <mutex>

inline bool hasHardwareMjpeg() {
    MFT_REGISTER_TYPE_INFO in{MFMediaType_Video, MFVideoFormat_MJPG};
    IMFActivate** arr{};
    UINT32 count{};
    if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER,
        MFT_ENUM_FLAG_SORTANDFILTER | MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_ASYNCMFT,
        &in, nullptr, &arr, &count))) return false;
    for (UINT32 i = 0; i < count; ++i) arr[i]->Release();
    CoTaskMemFree(arr);
    return count > 0;
}

struct Device { wstring name, path; };

inline wstring attribute(IMFAttributes* a, REFGUID id) {
    wchar_t* value{};
    if (FAILED(a->GetAllocatedString(id, &value, nullptr))) return {};
    wstring copy(value);
    CoTaskMemFree(value);
    return copy;
}

inline HRESULT deviceAttributes(IMFAttributes** out) {
    CHECK_HR(MFCreateAttributes(out, 2));
    return (*out)->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
}

inline HRESULT enumerate(vector<Device>& list) {
    list.clear();
    ComPtr<IMFAttributes> attrs;
    CHECK_HR(deviceAttributes(&attrs));
    IMFActivate** array{};
    UINT count{};
    CHECK_HR(MFEnumDeviceSources(attrs.Get(), &array, &count));
    for (UINT i = 0; i < count; ++i) {
        Device d{attribute(array[i], MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME),
                 attribute(array[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK)};
        if (d.name.empty()) d.name = L"Видеозахват";
        if (!d.path.empty()) list.push_back(d);
        array[i]->Release();
    }
    CoTaskMemFree(array);
    return S_OK;
}

constexpr UINT frameMessage = WM_APP + 1;
constexpr DWORD streamId = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

struct Update {
    ComPtr<IMFSample> sample;
    HRESULT status = S_OK;
    bool changed = false;
};

// One pending sample and at most one wakeup per active reader.
// No buffer locks, rendering, or synchronous window calls on the MF thread.
class Receiver final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFSourceReaderCallback> {
    std::mutex guard;
    HWND window{};
    UINT serial{};
    bool posted{};
    Update latest;
    ComPtr<IMFSourceReader> reader;

    void notify() {
        if (window && !posted) posted = PostMessageW(window, frameMessage, serial, 0) != FALSE;
    }
    void fail(HRESULT hr) {
        std::lock_guard lock(guard);
        if (!window) return;
        latest.status = hr;
        notify();
    }
    static HRESULT request(IMFSourceReader* r) {
        return r->ReadSample(streamId, 0, nullptr, nullptr, nullptr, nullptr);
    }
public:
    HRESULT start(HWND hwnd, UINT id, IMFSourceReader* r) {
        {
            std::lock_guard lock(guard);
            window = hwnd; serial = id; reader = r;
        }
        return request(r);
    }
    void stop() {
        ComPtr<IMFSourceReader> old;
        Update drop;
        {
            std::lock_guard lock(guard);
            window = nullptr;
            old.Swap(reader);
            drop = std::move(latest);
        }
    }
    Update take() {
        std::lock_guard lock(guard);
        posted = false;
        Update result;
        std::swap(result, latest);
        return result;
    }
    STDMETHODIMP OnReadSample(HRESULT hr, DWORD, DWORD flags, LONGLONG, IMFSample* sample) override {
        if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) {
            fail(FAILED(hr) ? hr : MF_E_END_OF_STREAM);
            return S_OK;
        }
        ComPtr<IMFSourceReader> next;
        ComPtr<IMFSample> drop;
        {
            std::lock_guard lock(guard);
            if (!window || FAILED(latest.status)) return S_OK;
            if (flags & (MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED | MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED)) {
                drop.Swap(latest.sample);
                latest.changed = true;
            }
            if (sample) {
                if (!drop) drop.Swap(latest.sample);
                latest.sample = sample;
                notify();
            }
            next = reader;
        }
        drop.Reset();
        hr = request(next.Get());
        if (FAILED(hr)) fail(hr);
        return S_OK;
    }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent* event) override {
        HRESULT hr{};
        if (event && SUCCEEDED(event->GetStatus(&hr)) && FAILED(hr)) fail(hr);
        return S_OK;
    }
    STDMETHODIMP OnFlush(DWORD) override { return S_OK; }
};

class Capture {
    ComPtr<IMFMediaSource> source;
    ComPtr<IMFSourceReader> reader;
    ComPtr<Receiver> callback;
    ComPtr<IMFDXGIDeviceManager> dxgiManager;
    UINT resetToken{};
    bool hwEnabled{};
    bool hwActive{};
    bool activeFull{};
    bool activeBt709{};
    Mode activeMode;
public:
    ~Capture() { close(); }
    bool isHwAttempt() const { return hwActive; }
    bool matchesActive() { return activeMode.kind ? matches(activeMode) : true; }
    void close() {
        if (callback) callback->stop(); // Break the callback/reader reference cycle first.
        reader.Reset();
        if (source) source->Shutdown();
        source.Reset();
        callback.Reset();
        dxgiManager.Reset();
        resetToken = 0;
        hwEnabled = hwActive = activeFull = activeBt709 = false;
        activeMode = {};
    }
    Update take() { return callback->take(); }
    HRESULT layout(Layout& out) {
        ComPtr<IMFMediaType> type;
        CHECK_HR(reader->GetCurrentMediaType(streamId, &type));
        CHECK_HR(out.read(type.Get()));
        if (hwActive && activeMode.kind) {
            // Intel HW M-JPEG MFT pads 1080p NV12 to 1088 rows with neutral gray (Y=128)
            // without setting MF_MT_MINIMUM_DISPLAY_APERTURE, and may omit range/matrix tags.
            if (out.w >= activeMode.w && out.w <= activeMode.w + 16 &&
                out.h >= activeMode.h && out.h <= activeMode.h + 16 &&
                (out.w != activeMode.w || out.h != activeMode.h)) {
                out.bufH = out.h;
                out.w = activeMode.w;
                out.h = activeMode.h;
                out.aspect = double(out.w) / out.h;
            }
            UINT32 v{};
            if (FAILED(type->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &v))) out.full = activeFull;
            if (FAILED(type->GetUINT32(MF_MT_YUV_MATRIX, &v))) out.bt709 = activeBt709;
        }
        return S_OK;
    }
    HRESULT open(const wstring& path, vector<Mode>& modes, ID3D11Device* d3dDevice = nullptr, bool preferHw = false) {
        close();
        ComPtr<IMFAttributes> attrs, options;
        CHECK_HR(deviceAttributes(&attrs));
        CHECK_HR(attrs->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, path.c_str()));
        CHECK_HR(MFCreateDeviceSource(attrs.Get(), &source));
        if (preferHw && d3dDevice && hasHardwareMjpeg()) {
            if (SUCCEEDED(MFCreateDXGIDeviceManager(&resetToken, &dxgiManager)) &&
                SUCCEEDED(dxgiManager->ResetDevice(d3dDevice, resetToken))) {
                hwEnabled = true;
            } else {
                dxgiManager.Reset();
                resetToken = 0;
            }
        }
        CHECK_HR(settings(&options, hwEnabled ? dxgiManager.Get() : nullptr));
        CHECK_HR(MFCreateSourceReaderFromMediaSource(source.Get(), options.Get(), &reader));
        return listModes(modes);
    }
#ifdef MONITOR_TEST
    HRESULT openFile(const wchar_t* file, vector<Mode>& modes) {
        close();
        ComPtr<IMFAttributes> options;
        CHECK_HR(settings(&options));
        CHECK_HR(MFCreateSourceReaderFromURL(file, options.Get(), &reader));
        return listModes(modes);
    }
#endif
    bool matches(const Mode& requested) {
        // Some readers can silently renegotiate a different USB format when adding a decoder.
        ComPtr<IMFMediaType> native;
        if (FAILED(reader->GetNativeMediaType(streamId, DWORD(MF_SOURCE_READER_CURRENT_TYPE_INDEX), &native)))
            return true; // Optional query on third-party sources.
        Mode actual;
        if (!describe(native.Get(), actual) || actual.w != requested.w || actual.h != requested.h ||
            actual.kind->format != requested.kind->format) return false;
        if (FAILED(MFGetAttributeRatio(native.Get(), MF_MT_FRAME_RATE, &actual.num, &actual.den)) ||
            !actual.den || !actual.num) return true;
        return std::abs(actual.fps() - requested.fps()) < 0.001;
    }
    HRESULT start(const vector<Mode>& modes, const Mode& requested, HWND hwnd, UINT generation, Layout& out) {
        const Mode* use = &requested;
        hwActive = false;
        if (hwEnabled && requested.kind->format == Format::MJPG) {
            hwActive = true;
        } else if (hwEnabled && requested.kind->format == Format::NV12) {
            for (const auto& candidate : modes) {
                if (candidate.kind->format == Format::MJPG &&
                    candidate.w == requested.w && candidate.h == requested.h &&
                    candidate.num == requested.num && candidate.den == requested.den) {
                    use = &candidate;
                    hwActive = true;
                    break;
                }
            }
        }
        return start(*use, hwnd, generation, out);
    }
    HRESULT start(const Mode& m, HWND hwnd, UINT generation, Layout& out) {
        activeMode = m;
        activeFull = MFGetAttributeUINT32(m.type.Get(), MF_MT_VIDEO_NOMINAL_RANGE, 0) == MFNominalRange_0_255;
        activeBt709 = MFGetAttributeUINT32(m.type.Get(), MF_MT_YUV_MATRIX,
            m.h >= 720 ? MFVideoTransferMatrix_BT709 : MFVideoTransferMatrix_BT601) == MFVideoTransferMatrix_BT709;
        ComPtr<IMFSourceReaderEx> ex;
        DWORD flags{};
        if (FAILED(reader.As(&ex)) || FAILED(ex->SetNativeMediaType(streamId, m.type.Get(), &flags))) {
            CHECK_HR(reader->SetCurrentMediaType(streamId, nullptr, m.type.Get()));
        }
        if (m.kind->format >= Format::MJPG) {
            HRESULT hr = MF_E_INVALIDMEDIATYPE;
            for (auto id : {MFVideoFormat_NV12, MFVideoFormat_YUY2, MFVideoFormat_I420,
                            MFVideoFormat_YV12, MFVideoFormat_RGB32}) {
                ComPtr<IMFMediaType> decoded;
                CHECK_HR(MFCreateMediaType(&decoded));
                CHECK_HR(decoded->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
                CHECK_HR(decoded->SetGUID(MF_MT_SUBTYPE, id));
                if (hwEnabled) {
                    MFSetAttributeSize(decoded.Get(), MF_MT_FRAME_SIZE, m.w, m.h);
                    MFSetAttributeRatio(decoded.Get(), MF_MT_FRAME_RATE, m.num, m.den);
                }
                hr = reader->SetCurrentMediaType(streamId, nullptr, decoded.Get());
                if (SUCCEEDED(hr) && matches(m)) break;
                if (SUCCEEDED(hr)) {
                    hr = MF_E_INVALIDMEDIATYPE;
                    CHECK_HR(reader->SetCurrentMediaType(streamId, nullptr, m.type.Get()));
                }
            }
            CHECK_HR(hr);
        } else {
            CHECK_HR(reader->SetCurrentMediaType(streamId, nullptr, m.type.Get()));
        }
        CHECK_HR(layout(out));
        if (out.w != m.w || out.h != m.h || !matches(m)) return MF_E_INVALIDMEDIATYPE;
        return callback->start(hwnd, generation, reader.Get());
    }
private:
    HRESULT settings(IMFAttributes** out, IMFDXGIDeviceManager* d3d = nullptr) {
        callback = Microsoft::WRL::Make<Receiver>();
        if (!callback) return E_OUTOFMEMORY;
        CHECK_HR(MFCreateAttributes(out, d3d ? 4 : 2));
        CHECK_HR((*out)->SetUINT32(MF_LOW_LATENCY, TRUE));
        if (d3d) {
            CHECK_HR((*out)->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));
            CHECK_HR((*out)->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, d3d));
        }
        return (*out)->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback.Get());
    }
    HRESULT listModes(vector<Mode>& modes) {
        modes.clear();
        CHECK_HR(reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE));
        CHECK_HR(reader->SetStreamSelection(streamId, TRUE));
        for (DWORD i = 0; ; ++i) {
            ComPtr<IMFMediaType> t;
            HRESULT hr = reader->GetNativeMediaType(streamId, i, &t);
            if (hr == MF_E_NO_MORE_TYPES) break;
            CHECK_HR(hr);
            Mode m;
            if (!describe(t.Get(), m) ||
                FAILED(MFGetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, &m.num, &m.den)) ||
                !m.num || !m.den) continue;
            modes.push_back(m);
        }
        std::sort(modes.begin(), modes.end(), [](const Mode& a, const Mode& b) {
            if (a.w != b.w) return a.w > b.w;
            if (a.h != b.h) return a.h > b.h;
            if (a.fps() != b.fps()) return a.fps() > b.fps();
            return a.kind->id.Data1 < b.kind->id.Data1;
        });
        modes.erase(std::unique(modes.begin(), modes.end(), [](const Mode& a, const Mode& b) {
            return a.w == b.w && a.h == b.h && a.fps() == b.fps() && a.kind == b.kind;
        }), modes.end());
        return modes.empty() ? MF_E_INVALIDMEDIATYPE : S_OK;
    }
};
