#pragma once

namespace {
struct PacketSource {
    BYTE data[8]{1,2,3,4,5,6,7,8};
    UINT released{};
    HRESULT GetBuffer(BYTE** p, UINT* n, DWORD* flags, UINT64*, UINT64*) {
        if (released==2) return AUDCLNT_S_BUFFER_EMPTY;
        *p=released ? nullptr : data;
        *n=4;
        *flags=released ? AUDCLNT_BUFFERFLAGS_SILENT : AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY;
        return S_OK;
    }
    HRESULT ReleaseBuffer(UINT n) {
        REQUIRE(n==4);
        ++released;
        return S_OK;
    }
};

struct PacketSink {
    BYTE buffer[8]{};
    UINT writes{};
    bool lost{};
    HRESULT GetBuffer(UINT n, BYTE** p) {
        REQUIRE(n==3);
        if (lost) return AUDCLNT_E_DEVICE_INVALIDATED;
        *p=buffer;
        return S_OK;
    }
    HRESULT ReleaseBuffer(UINT n, DWORD flags) {
        REQUIRE(n==3 && flags==DWORD(writes ? AUDCLNT_BUFFERFLAGS_SILENT : 0));
        ++writes;
        return S_OK;
    }
    HRESULT write(const BYTE* data, UINT frames, DWORD flags) {
        return audio::submit(this,3,2,data,frames,flags);
    }
};

HRESULT checkHalfRate() {
    WAVEFORMATEX input{WAVE_FORMAT_IEEE_FLOAT,1,96000,384000,4,32,0};
    WAVEFORMATEX mix{WAVE_FORMAT_IEEE_FLOAT,2,48000,384000,8,32,0};
    REQUIRE(audio::HalfRate::supported(input,mix));
    REQUIRE(!audio::HalfRate::supported(input,input) && !audio::HalfRate::supported(mix,mix));
    WAVEFORMATEXTENSIBLE ext{};
    ext.Format=input;
    ext.Format.wFormatTag=WAVE_FORMAT_EXTENSIBLE;
    ext.SubFormat=MFAudioFormat_Float;
    REQUIRE(!audio::HalfRate::supported(ext.Format,mix));
    ext.Format.cbSize=sizeof(ext)-sizeof(input);
    REQUIRE(audio::HalfRate::supported(ext.Format,mix));
    ext.SubFormat=MFAudioFormat_PCM;
    REQUIRE(!audio::HalfRate::supported(ext.Format,mix));

    constexpr double pi=3.141592653589793;
    double peakError=0, stopPeak=0;
    vector<float> src(4096), whole(2048), split(2048);
    for (int hz : {0,20,440,1000,8000,16000,18000,19000,20000,28000,29000,32000,40000,47990,48000}) {
        const double step=2*pi*hz/96000;
        for (size_t i=0; i<src.size(); ++i) src[i]=float(cos(i*step));
        audio::HalfRate reference, packets;
        REQUIRE(reference.convert(src.data(),UINT(src.size()),whole.data())==whole.size());
        UINT at=0, produced=0;
        for (UINT n : {1u,959u,1u,127u,31u,960u,2017u}) {
            produced+=packets.convert(src.data()+at,n,split.data()+produced);
            at+=n;
        }
        REQUIRE(at==src.size() && produced==whole.size() && whole==split);
        for (size_t i=64; i<whole.size(); ++i) {
            REQUIRE(std::isfinite(whole[i]));
            if (hz<=20000) peakError=std::max(peakError,std::abs(whole[i]-cos((2*i+1-63)*step)));
            else stopPeak=std::max(stopPeak,std::abs(double(whole[i])));
        }
    }
    printf("96 to 48 kHz: test tone peak error %.8g, alias peak %.8g\n",peakError,stopPeak);
    REQUIRE(peakError<.000003 && stopPeak<.000003);
    audio::HalfRate silence;
    const float impulse=1;
    REQUIRE(silence.convert(&impulse,1,whole.data())==0 && !silence.silent());
    REQUIRE(silence.convert(nullptr,129,whole.data())==65 && whole[31]==.5f && silence.silent());
    REQUIRE(silence.convert(nullptr,128,whole.data())==64);
    for (UINT i=0;i<64;++i) REQUIRE(whole[i]==0);
    puts("PASS mono rate selection, audible tones, alias rejection, odd packets and silent tail");
    return S_OK;
}

// Optional real shared-mode output. Never capture audio or alter mixer settings.
HRESULT checkSpeakers(IMMDeviceEnumerator* devices) {
    ComPtr<IMMDevice> speakers;
    RUN(devices->GetDefaultAudioEndpoint(eRender,eConsole,&speakers));
    {
        WAVEFORMATEX input{WAVE_FORMAT_IEEE_FLOAT,1,96000,384000,4,32,0};
        audio::Output output;
        RUN(output.open(speakers.Get(),&input,100000));
        vector<float> zeros(959);
        RUN(output.write(reinterpret_cast<const BYTE*>(zeros.data()),959,0));
        RUN(output.write(nullptr,961,AUDCLNT_BUFFERFLAGS_SILENT));
        RUN(output.write(nullptr,2049,AUDCLNT_BUFFERFLAGS_SILENT|AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY));
        REQUIRE(output.playing);
        RUN(output.client->Stop());
        printf("PASS silent 96000 mono to shared output, half rate %d\n",int(output.halfRate));
    }
    for (WORD channels : {WORD(1),WORD(2)}) {
        const DWORD rate=channels==1 ? 44100 : 48000;
        WAVEFORMATEX format{WAVE_FORMAT_IEEE_FLOAT,channels,rate,rate*channels*4,WORD(channels*4),32,0};
        audio::Output output;
        RUN(output.open(speakers.Get(),&format,100000));
        REQUIRE(output.prime>0 && output.prime<=output.capacity);
        vector<BYTE> zeros(output.capacity*output.stride);
        RUN(output.write(zeros.data(),output.prime-1,0));
        REQUIRE(!output.playing);
        RUN(output.write(nullptr,1,AUDCLNT_BUFFERFLAGS_SILENT));
        REQUIRE(output.playing);
        UINT padding{};
        for (int i=0; i<100; ++i) {
            Sleep(10);
            RUN(output.client->GetCurrentPadding(&padding));
            if (!padding) break;
        }
        REQUIRE(!padding);
        RUN(output.client->Stop());
        printf("PASS silent shared output %lu Hz, %u ch, prime %u, capacity %u frames\n",
               rate,channels,output.prime,output.capacity);
    }
    return S_OK;
}

HRESULT checkAudio(const vector<Device>& list) {
    RUN(checkHalfRate());
    PacketSource source;
    PacketSink sink;
    RUN(audio::drain(&source,sink));
    REQUIRE(source.released==2 && sink.writes==2);
    REQUIRE(!memcmp(sink.buffer,source.data+2,6) && !sink.buffer[6]);
    RUN(audio::submit(&sink,0,2,source.data,4,0));
    REQUIRE(sink.writes==2 && FAILED(sink.write(nullptr,4,0)));
    source.released=0;
    sink.lost=true;
    REQUIRE(audio::drain(&source,sink)==AUDCLNT_E_DEVICE_INVALIDATED && source.released==1);
    puts("PASS audio packets, overflow, silence and release on output loss");

    auto notify=Microsoft::WRL::Make<audio::Changes>();
    REQUIRE(notify && notify->changed.IsValid() && notify->available.IsValid());
    RUN(notify->OnDefaultDeviceChanged(eCapture,eConsole,nullptr));
    RUN(notify->OnDefaultDeviceChanged(eRender,eCommunications,nullptr));
    REQUIRE(WaitForSingleObject(notify->changed.Get(),0)==WAIT_TIMEOUT);
    RUN(notify->OnDefaultDeviceChanged(eRender,eConsole,nullptr));
    REQUIRE(WaitForSingleObject(notify->changed.Get(),0)==WAIT_OBJECT_0);
    RUN(notify->OnDeviceStateChanged(nullptr,DEVICE_STATE_ACTIVE));
    REQUIRE(WaitForSingleObject(notify->available.Get(),0)==WAIT_OBJECT_0);
    REQUIRE(WaitForSingleObject(notify->changed.Get(),0)==WAIT_TIMEOUT);
    REQUIRE(audio::videoContainer(L"absent-test-device")==GUID_NULL);
    constexpr GUID root{0,0,0,{255,255,255,255,255,255,255,255}};
    REQUIRE(!audio::physical(GUID_NULL) && !audio::physical(root));
    audio::Monitor sound;
    for (int i=0; i<10; ++i) {
        sound.start(L"absent-test-device");
        sound.close();
    }
    puts("PASS audio notifications, missing source and repeated stop");

    ComPtr<IMMDeviceEnumerator> devices;
    RUN(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&devices)));
    ComPtr<IMMDevice> input;
    GUID absent{};
    RUN(CoCreateGuid(&absent));
    REQUIRE(audio::findInput(devices.Get(),root,input)==E_INVALIDARG && !input);
    REQUIRE(audio::findInput(devices.Get(),absent,input)==HRESULT_FROM_WIN32(ERROR_NOT_FOUND) && !input);
    RUN(devices->RegisterEndpointNotificationCallback(notify.Get()));
    std::atomic<bool> playing{false};
    const HRESULT noAudio=audio::stream(devices.Get(),absent,notify->available.Get(),notify->changed.Get(),playing);
    REQUIRE(!playing);
    RUN(devices->UnregisterEndpointNotificationCallback(notify.Get()));
    REQUIRE(noAudio==HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
    UINT matched{};
    for (const auto& device : list) {
        const GUID id=audio::videoContainer(device.path.c_str());
        if (!audio::physical(id) || FAILED(audio::findInput(devices.Get(),id,input))) continue;
        REQUIRE(input && audio::inputContainer(input.Get())==id);
        ++matched;
    }
    printf("PASS no default mic fallback, %u matched USB sources (properties only)\n",matched);
    if (GetEnvironmentVariableW(L"HDMI_TEST_SPEAKERS",nullptr,0)) RUN(checkSpeakers(devices.Get()));
    return S_OK;
}
} // namespace
