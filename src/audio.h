#pragma once
#include "video.h"
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <cfgmgr32.h>
#include <wrl/wrappers/corewrappers.h>
#include <thread>
#include <initguid.h>
#include <devpkey.h>
#include <functiondiscoverykeys_devpkey.h>

namespace audio {
using Microsoft::WRL::Wrappers::Event;

inline bool physical(GUID id) {
    // The computer's container can include unrelated built-in microphones.
    constexpr GUID computer{0,0,0,{0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}};
    return id!=GUID_NULL && id!=computer;
}

inline GUID videoContainer(const wchar_t* path) {
    wchar_t instance[MAX_DEVICE_ID_LEN]{};
    DEVPROPTYPE type{};
    ULONG size=sizeof(instance);
    if (CM_Get_Device_Interface_PropertyW(path,&DEVPKEY_Device_InstanceId,&type,
            reinterpret_cast<BYTE*>(instance),&size,0)!=CR_SUCCESS ||
        type!=DEVPROP_TYPE_STRING || _wcsnicmp(instance,L"USB\\",4)) return {};
    DEVINST node{};
    if (CM_Locate_DevNodeW(&node,instance,CM_LOCATE_DEVNODE_NORMAL)!=CR_SUCCESS) return {};
    GUID id{};
    size=sizeof(id);
    if (CM_Get_DevNode_PropertyW(node,&DEVPKEY_Device_ContainerId,&type,
            reinterpret_cast<BYTE*>(&id),&size,0)!=CR_SUCCESS || type!=DEVPROP_TYPE_GUID) return {};
    return id;
}

inline GUID inputContainer(IMMDevice* device) {
    ComPtr<IPropertyStore> store;
    if (FAILED(device->OpenPropertyStore(STGM_READ,&store))) return {};
    PROPVARIANT value{};
    GUID id{};
    if (SUCCEEDED(store->GetValue(PKEY_Device_ContainerId,&value)) &&
        value.vt==VT_CLSID && value.puuid) id=*value.puuid;
    PropVariantClear(&value);
    return id;
}

inline HRESULT findInput(IMMDeviceEnumerator* devices, GUID card, ComPtr<IMMDevice>& input) {
    input.Reset();
    if (!physical(card)) return E_INVALIDARG;
    ComPtr<IMMDeviceCollection> list;
    CHECK_HR(devices->EnumAudioEndpoints(eCapture,DEVICE_STATE_ACTIVE,&list));
    UINT count{};
    CHECK_HR(list->GetCount(&count));
    for (UINT i=0; i<count; ++i) {
        ComPtr<IMMDevice> device;
        if (SUCCEEDED(list->Item(i,&device)) && inputContainer(device.Get())==card) {
            input=std::move(device);
            return S_OK;
        }
    }
    return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}

// Keep the capture mix format all the way to the shared Windows mixer.
// Windows handles channel mapping, rate conversion and per-app volume.
inline HRESULT activate(IMMDevice* device, ComPtr<IAudioClient>& client) {
    return device->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,
        reinterpret_cast<void**>(client.ReleaseAndGetAddressOf()));
}

template<class Sink>
HRESULT submit(Sink* sink, UINT available, UINT stride, const BYTE* data, UINT frames, DWORD flags) {
    const UINT n=std::min(frames,available);
    if (!n) return S_OK;
    const bool silent=(flags&AUDCLNT_BUFFERFLAGS_SILENT)!=0;
    if (!silent && (!data || !stride || frames>SIZE_MAX/stride)) return E_INVALIDARG;
    BYTE* dest{};
    CHECK_HR(sink->GetBuffer(n,&dest));
    // Keep the newest frames on overflow. A silent packet may have no data.
    if (!silent) memcpy(dest,data+(frames-n)*stride,n*stride);
    return sink->ReleaseBuffer(n,silent ? AUDCLNT_BUFFERFLAGS_SILENT : 0);
}

struct Output {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> sink;
    UINT capacity{}, prime{}, stride{};
    bool playing{};

    HRESULT open(IMMDevice* device, const WAVEFORMATEX* format, REFERENCE_TIME capturePeriod) {
        CHECK_HR(activate(device,client));
        REFERENCE_TIME period{};
        CHECK_HR(client->GetDevicePeriod(&period,nullptr));
        period=std::max(period,capturePeriod);
        stride=format->nBlockAlign;
        if (!stride || !format->nSamplesPerSec || period<=0) return E_INVALIDARG;
        CHECK_HR(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
            3*period,0,format,nullptr));
        CHECK_HR(client->GetBufferSize(&capacity));
        if (!capacity) return E_FAIL;
        // Two engine periods at startup, one spare for scheduling jitter.
        prime=std::min(capacity,UINT(2*period*format->nSamplesPerSec/10000000));
        return client->GetService(IID_PPV_ARGS(&sink));
    }

    HRESULT write(const BYTE* data, UINT frames, DWORD flags) {
        UINT queued{};
        CHECK_HR(client->GetCurrentPadding(&queued));
        if (queued>=capacity) return S_OK;
        CHECK_HR(submit(sink.Get(),capacity-queued,stride,data,frames,flags));
        if (!playing && (queued>=prime || frames>=prime-queued)) {
            CHECK_HR(client->Start());
            playing=true;
        }
        return S_OK;
    }
};

template<class Source, class Destination>
HRESULT drain(Source* source, Destination& output) {
    for (;;) {
        BYTE* data{};
        UINT frames{};
        DWORD flags{};
        HRESULT hr=source->GetBuffer(&data,&frames,&flags,nullptr,nullptr);
        if (hr==AUDCLNT_S_BUFFER_EMPTY) return S_OK;
        CHECK_HR(hr);
        hr=output.write(data,frames,flags);
        CHECK_HR(source->ReleaseBuffer(frames));
        CHECK_HR(hr);
    }
}

inline HRESULT stream(IMMDeviceEnumerator* devices, GUID card, HANDLE stop, HANDLE changed) {
    ComPtr<IMMDevice> input, speakers;
    CHECK_HR(findInput(devices,card,input));
    CHECK_HR(devices->GetDefaultAudioEndpoint(eRender,eConsole,&speakers));
    Event packet(CreateEventW(nullptr,FALSE,FALSE,nullptr));
    if (!packet.IsValid()) return E_OUTOFMEMORY;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> source;
    Output output;
    CHECK_HR(activate(input.Get(),client));
    REFERENCE_TIME period{};
    CHECK_HR(client->GetDevicePeriod(&period,nullptr));
    WAVEFORMATEX* format{};
    CHECK_HR(client->GetMixFormat(&format));
    HRESULT hr=client->Initialize(AUDCLNT_SHAREMODE_SHARED,AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                  0,0,format,nullptr);
    if (SUCCEEDED(hr)) hr=client->SetEventHandle(packet.Get());
    if (SUCCEEDED(hr)) hr=output.open(speakers.Get(),format,period);
    CoTaskMemFree(format);
    CHECK_HR(hr);
    CHECK_HR(client->GetService(IID_PPV_ARGS(&source)));
    HANDLE events[]{stop,changed,packet.Get()};
    if (WaitForSingleObject(stop,0)==WAIT_OBJECT_0) return S_OK;
    CHECK_HR(client->Start());
    for (;;) {
        const DWORD wake=WaitForMultipleObjects(ARRAYSIZE(events),events,FALSE,2000);
        if (wake==WAIT_OBJECT_0 || wake==WAIT_OBJECT_0+1) break;
        if (wake!=WAIT_OBJECT_0+2) { hr=E_FAIL; break; }
        hr=drain(source.Get(),output);
        if (FAILED(hr)) break;
    }
    client->Stop();
    if (output.playing) output.client->Stop();
    return hr;
}

class Changes final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient> {
public:
    Event changed{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    // A new endpoint can unblock a missing input. Leave a working pair alone.
    Event available{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow==eRender && role==eConsole) SetEvent(changed.Get());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD state) override {
        if (state==DEVICE_STATE_ACTIVE) SetEvent(available.Get());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { SetEvent(available.Get()); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

inline void monitor(const wchar_t* path, HANDLE stop) {
    const GUID card=videoContainer(path);
    if (!physical(card)) return;
    auto notify=Microsoft::WRL::Make<Changes>();
    if (!notify || !notify->changed.IsValid() || !notify->available.IsValid()) return;
    HANDLE events[]{stop,notify->changed.Get(),notify->available.Get()};
    while (WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
        ComPtr<IMMDeviceEnumerator> devices;
        HRESULT hr=CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&devices));
        if (SUCCEEDED(hr)) {
            const bool registered=SUCCEEDED(devices->RegisterEndpointNotificationCallback(notify.Get()));
            ResetEvent(notify->available.Get());
            hr=stream(devices.Get(),card,stop,notify->changed.Get());
            // Audio can enumerate later than video, or be temporarily unavailable.
            if (FAILED(hr)) {
                const bool missing=hr==HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
                WaitForMultipleObjects(ARRAYSIZE(events),events,FALSE,registered && missing ? 15000 : 3000);
            }
            if (registered) devices->UnregisterEndpointNotificationCallback(notify.Get());
        } else WaitForSingleObject(stop,3000);
    }
}

class Monitor {
    Event stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::thread worker;
public:
    ~Monitor() { close(); }
    void start(const wstring& path) {
        close();
        if (!stop.IsValid()) return;
        ResetEvent(stop.Get());
        try {
            worker=std::thread([path,done=stop.Get()] {
                if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return;
                monitor(path.c_str(),done);
                CoUninitialize();
            });
        } catch (const std::exception&) {
            // Running out of thread resources must not interrupt video.
        }
    }
    void close() {
        if (!worker.joinable()) return;
        SetEvent(stop.Get());
        worker.join();
    }
};
} // namespace audio
