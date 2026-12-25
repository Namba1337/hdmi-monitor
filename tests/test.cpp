// Exercise the real Win32 window procedure without opening a camera.
#include "main.cpp"
#include <cstdio>

#define REQUIRE(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return E_FAIL; } } while (0)
#define RUN(x) do { const HRESULT code = (x); if (FAILED(code)) { printf("FAIL line %d: %s -> %08lX\n", __LINE__, #x, code); return code; } } while (0)

struct Probe {
    static ID3D11Device* device(Renderer& r) { return r.device.Get(); }
    static ID3D11DeviceContext* context(Renderer& r) { return r.ctx.Get(); }
    template<class Check>
    static HRESULT inspect(Renderer& r, Check check) {
        ComPtr<ID3D11Texture2D> back, staging;
        RUN(r.chain->GetBuffer(0, IID_PPV_ARGS(&back)));
        D3D11_TEXTURE2D_DESC d{};
        back->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d.BindFlags = d.MiscFlags = 0;
        RUN(r.device->CreateTexture2D(&d, nullptr, &staging));
        r.ctx->CopyResource(staging.Get(), back.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        RUN(r.ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
        const auto at = [&](UINT x, UINT y) {
            return static_cast<BYTE*>(mapped.pData) + y * mapped.RowPitch + x * 4;
        };
        HRESULT hr=check(at,d.Width,d.Height);
        r.ctx->Unmap(staging.Get(), 0);
        return hr;
    }
    static HRESULT pixel(Renderer& r, UINT x, UINT y, int red, int green, int blue) {
        return inspect(r,[&](auto at, UINT w, UINT h) -> HRESULT {
            REQUIRE(x<w && y<h);
            auto p=at(x,y);
            const bool ok=abs(p[2]-red)<6 && abs(p[1]-green)<6 && abs(p[0]-blue)<6;
            if (!ok) printf("Pixel %u,%u: %d %d %d\n", x,y,p[2],p[1],p[0]);
            REQUIRE(ok);
            return S_OK;
        });
    }
    static HRESULT perimeter(Renderer& r, UINT width, UINT height) {
        return inspect(r,[&](auto at, UINT w, UINT h) -> HRESULT {
            REQUIRE(w==width && h==height);
            for (UINT x=0; x<w; ++x) REQUIRE(at(x,0)[0]>249 && at(x,h-1)[0]>249);
            for (UINT y=0; y<h; ++y) REQUIRE(at(0,y)[0]>249 && at(w-1,y)[0]>249);
            return S_OK;
        });
    }
};

HRESULT makeSample(const vector<BYTE>& bytes, IMFSample** out) {
    ComPtr<IMFMediaBuffer> b;
    RUN(MFCreateMemoryBuffer(DWORD(bytes.size()), &b));
    BYTE* p{};
    RUN(b->Lock(&p, nullptr, nullptr));
    memcpy(p, bytes.data(), bytes.size());
    b->Unlock();
    RUN(b->SetCurrentLength(DWORD(bytes.size())));
    RUN(MFCreateSample(out));
    return (*out)->AddBuffer(b.Get());
}

#include "textcheck.h"
#include "audiocheck.h"

HRESULT checkRender(HWND hwnd) {
    Renderer r;
    for (auto f : {Format::YUY2, Format::UYVY, Format::NV12, Format::RGB32, Format::I420, Format::YV12}) {
        vector<BYTE> bytes;
        LONG stride = 4;
        if (f == Format::RGB32) {
            stride = -16;
            bytes = {255,0,0,0,255,0,0,0,255,0,0,0,255,0,0,0,
                     0,0,255,0,0,0,255,0,0,0,255,0,0,0,255,0};
        } else if (f == Format::YUY2 || f == Format::UYVY) {
            stride = 12;
            for (int i=0; i<2; ++i) {
                bytes.insert(bytes.end(), {81,90,81,240,81,90,81,240,0,0,0,0});
            }
            if (f == Format::UYVY)
                for (size_t i=0; i<bytes.size(); i+=2) std::swap(bytes[i], bytes[i+1]);
        } else {
            bytes = {81,81,81,81,81,81,81,81};
            if (f == Format::NV12) bytes.insert(bytes.end(), {90,240,90,240});
            if (f == Format::I420) bytes.insert(bytes.end(), {90,90,240,240});
            if (f == Format::YV12) bytes.insert(bytes.end(), {240,240,90,90});
        }
        Layout l{f,4,2,stride,2,false,false};
        if (f == Format::YUY2) {
            RUN(r.open(hwnd, l));
            printf("D3D11: %s\n", r.warp ? "WARP" : "hardware");
        } else RUN(r.configure(l));
        ComPtr<IMFSample> s;
        RUN(makeSample(bytes, &s));
        RUN(r.upload(s.Get()));
        RUN(r.draw());
        RUN(Probe::pixel(r,80,2,0,0,0));
        RUN(Probe::pixel(r,80,25,255,0,0));
        for (auto filter : {Filter::Text,Filter::Sharp}) {
            r.setFilter(filter);
            REQUIRE(r.currentFilter()==(f==Format::NV12 && !r.warp ? filter : Filter::Original));
            RUN(r.draw());
            RUN(Probe::pixel(r,80,25,255,0,0));
        }
        r.setFilter(Filter::Original);
        if (f == Format::RGB32) RUN(Probe::pixel(r,80,95,0,0,255));
        RUN(r.present());
        bytes.resize(3);
        RUN(makeSample(bytes,&s));
        REQUIRE(r.upload(s.Get()) == MF_E_BUFFERTOOSMALL);
    }
    // Padded NV12 with no padding after the final UV row. A truncated update
    // must not replace the luma of the previously uploaded frame.
    RUN(r.configure({Format::NV12,4,4,8,1,false,false}));
    vector<BYTE> padded(44,0);
    for (size_t y=0;y<4;++y) std::fill_n(padded.begin()+y*8,4,BYTE(81));
    for (size_t y=4;y<6;++y) {
        padded[y*8]=padded[y*8+2]=90;
        padded[y*8+1]=padded[y*8+3]=240;
    }
    ComPtr<IMFSample> sample;
    RUN(makeSample(padded,&sample));
    RUN(r.upload(sample.Get()));
    sample.Reset();
    std::fill_n(padded.begin(),32,BYTE(16));
    padded.pop_back();
    RUN(makeSample(padded,&sample));
    REQUIRE(r.upload(sample.Get())==MF_E_BUFFERTOOSMALL);
    RUN(r.draw());
    RUN(Probe::pixel(r,80,100,255,0,0));
    padded.push_back(240);
    RUN(makeSample(padded,&sample));
    RUN(r.upload(sample.Get()));
    RUN(r.draw());
    RUN(Probe::pixel(r,80,100,179,0,0));
    puts("PASS padded NV12, last UV byte, retained frame and replacement");
    r.reset();
    puts("PASS six pixel formats, orientation, padding, bars, short buffers");
    return S_OK;
}

HRESULT checkDesktop(HWND hwnd) {
    struct Case { int fw,fh,w,h; bool portrait; UINT turn{}; };
    for (auto c : {Case{1920,1080,1728,1080,false}, Case{1920,1080,675,1080,true},
                   Case{1080,1920,1080,1728,true}, Case{1050,1680,1050,1680,true},
                   Case{1680,1050,1680,1050,false,1}, Case{1920,1080,1728,1080,true,1},
                   Case{1920,1080,1728,1080,true,2}}) {
        const int sw=c.portrait ? 1200 : 1920, sh=c.portrait ? 1920 : 1200;
        REQUIRE(SetWindowPos(hwnd,nullptr,0,0,sw,sh,SWP_NOZORDER|SWP_NOACTIVATE));
        Layout l{Format::NV12,UINT(c.fw),UINT(c.fh),c.fw,double(c.fw)/c.fh,false,true};
        Renderer r;
        RUN(r.open(hwnd,l,View::Whole,c.portrait,c.turn));
        const int left=(c.fw-c.w)/2, top=(c.fh-c.h)/2;
        const int side=std::max(c.w,c.h)/10;
        // White single-pixel perimeter, gray desktop, centered square.
        vector<BYTE> bytes(c.fw*c.fh*3/2,128);
        std::fill_n(bytes.begin(),c.fw*c.fh,BYTE(16));
        for (int y=0; y<c.h; ++y) for (int x=0; x<c.w; ++x) {
            bool edge=x==0 || x==c.w-1 || y==0 || y==c.h-1;
            bool square=x>=(c.w-side)/2 && x<(c.w-side)/2+side &&
                        y>=(c.h-side)/2 && y<(c.h-side)/2+side;
            bool mark=x<c.w/4 && y<c.h/4;
            bytes[(y+top)*c.fw+x+left]=edge || square ? 235 : mark ? 71 : 126;
        }
        ComPtr<IMFSample> s;
        RUN(makeSample(bytes,&s));
        RUN(r.upload(s.Get()));
        s.Reset();
        RUN(r.draw());
        const int original = (left || top) ? 0 : 255;
        RUN(Probe::pixel(r,0,0,original,original,original));
        RUN(r.setView(View::Desktop,c.portrait,c.turn));
        RUN(r.draw());
        RUN(Probe::perimeter(r,sw,sh));
        r.setFilter(Filter::Text);
        RUN(r.draw());
        RUN(Probe::perimeter(r,sw,sh));
        r.setFilter(Filter::Sharp);
        RUN(r.draw());
        RUN(Probe::perimeter(r,sw,sh));
        // The source's top-left marker must move to the correct corner.
        const int mx=c.portrait && c.turn==1 ? sw-100 : 100;
        const int my=c.portrait && c.turn==2 ? sh-100 : 100;
        RUN(Probe::pixel(r,mx,my,64,64,64));
        for (int delta : {-100,-92,92,100}) {
            int gray=abs(delta)<96 ? 255 : 128;
            RUN(Probe::pixel(r,sw/2+delta,sh/2,gray,gray,gray));
            RUN(Probe::pixel(r,sw/2,sh/2+delta,gray,gray,gray));
        }
        r.setFilter(Filter::Original);
        RUN(r.setView(View::Whole,c.portrait,c.turn));
        RUN(r.draw());
        RUN(Probe::pixel(r,0,0,original,original,original));
        printf("PASS NV12 %dx%d in %dx%d -> %dx%d, turn=%u, perimeter, marker, square, restore\n",
               c.w,c.h,c.fw,c.fh,sw,sh,c.turn);
        r.reset();
    }
    Layout hd{Format::NV12,1280,720,1280,16./9,false,true};
    REQUIRE(region(hd,View::Whole,true).width==1.f);
    REQUIRE(region(hd,View::Desktop,false).aspect==1.6);
    hd.aspect=4./3;
    REQUIRE(region(hd,View::Desktop,false).aspect==hd.aspect);
    REQUIRE(SetWindowPos(hwnd,nullptr,0,0,160,120,SWP_NOZORDER|SWP_NOACTIVATE));
    return S_OK;
}

HRESULT checkFile(HWND hwnd, const wchar_t* file) {
    Capture c;
    vector<Mode> modes;
    RUN(c.openFile(file, modes));
    REQUIRE(!modes.empty() && modes.front().kind->format == Format::MJPG);
    Layout l;
    RUN(c.start(modes.front(), hwnd, 17, l));
    printf("MJPG decoded to format %u, %ux%u\n", UINT(l.format), l.w, l.h);
    Renderer r;
    RUN(r.open(hwnd, l));
    Sleep(200); // Let the reader outrun the consumer.
    DWORD start = GetTickCount();
    int samples = 0;
    LONGLONG finalTime = -1;
    for (;;) {
        MSG m{};
        if (!PeekMessageW(&m, hwnd, frameMessage, frameMessage, PM_REMOVE)) {
            REQUIRE(GetTickCount()-start < 5000);
            Sleep(1);
            continue;
        }
        REQUIRE(m.wParam == 17);
        REQUIRE(!PeekMessageW(&m, hwnd, frameMessage, frameMessage, PM_NOREMOVE));
        auto u = c.take();
        if (u.changed) { RUN(c.layout(l)); RUN(r.configure(l)); }
        if (u.sample) {
            ++samples;
            RUN(u.sample->GetSampleTime(&finalTime));
            RUN(r.upload(u.sample.Get()));
            RUN(r.draw());
            RUN(Probe::pixel(r,80,60,255,0,0));
            RUN(r.present());
        }
        if (u.status == MF_E_END_OF_STREAM) break;
        RUN(u.status);
    }
    REQUIRE(samples > 0 && samples < 120);
    REQUIRE(std::abs(finalTime - 119LL * 10000000 / 30) <= 10);
    printf("PASS async MJPG, delivered %d of 120, one wakeup, EOS\n", samples);
    c.close();
    r.reset();
    for (UINT n=0; n<20; ++n) {
        RUN(c.openFile(file,modes));
        RUN(c.start(modes.front(), hwnd, n+20, l));
        if (n%2) Sleep(1);
        c.close();
    }
    puts("PASS 20 starts and stops with asynchronous reads");
    return S_OK;
}

HRESULT checkPreview() {
    HWND h=createWindow(GetModuleHandleW(nullptr));
    REQUIRE(h && app.video);
    MSG init{};
    REQUIRE(PeekMessageW(&init,h,initMessage,initMessage,PM_REMOVE));
    // Bypass startup/auto-open. The fake symbolic link cannot match a physical camera.
    app.saved={};
    app.path=L"synthetic-test";
    app.devices={{L"USB test",app.path}};
    app.modes={{4,2,30,1,&kinds[2],{}}};
    app.selected=0;
    app.active=true;
    ShowWindow(h,SW_SHOWNOACTIVATE);
    app.arrange();
    Layout layout{Format::NV12,4,2,4,2,false,false};
    RUN(app.render.open(app.video,layout));
    Update frame;
    RUN(makeSample({81,81,81,81,81,81,81,81,90,240,90,240},&frame.sample));
    app.receive(frame);
    REQUIRE(app.visible && IsWindowVisible(app.video));
    const UINT videoSerial=app.serial;
    REQUIRE(IsWindowVisible(app.buttons[soundId]) && IsWindowEnabled(app.buttons[soundId]));
    for (bool enabled : {false,true,false,true}) {
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(soundId,BN_CLICKED),0);
        REQUIRE(app.saved.audioEnabled==enabled && app.serial==videoSerial && app.visible && app.active);
        app.receive(frame);
        REQUIRE(app.serial==videoSerial && app.visible && !app.sound.playing());
    }
    puts("PASS sound button cycles preserve the synthetic video session");
    app.command(fullId);
    REQUIRE(!IsWindowVisible(app.buttons[soundId]));
    REQUIRE(app.full && !IsWindowVisible(app.buttons[deviceId]));
    const auto session=app.serial;
    for (auto filter : {Filter::Text,Filter::Sharp,Filter::Original}) {
        app.setFilter(filter);
        REQUIRE(app.active && app.full && app.serial==session);
        REQUIRE(app.render.currentFilter()==(app.render.warp ? Filter::Original : filter));
    }
    if (!app.render.warp) {
        app.setFilter(Filter::Sharp);
        RUN(app.render.configure({Format::YUY2,4,2,8,2,false,false}));
        app.render.setFilter(app.saved.filter);
        REQUIRE(app.displayedFilter()==Filter::Original && app.saved.filter==Filter::Sharp);
        app.setFilter(Filter::Text);
        REQUIRE(app.saved.filter==Filter::Sharp);
        RUN(app.render.configure(layout));
        app.render.setFilter(app.saved.filter);
        REQUIRE(app.displayedFilter()==Filter::Sharp && app.serial==session);
    }
    app.changeView(View::Desktop);
    REQUIRE(app.active && app.visible && app.full && app.serial==session && app.saved.view==View::Desktop);
    SendMessageW(h,WM_DISPLAYCHANGE,32,0);
    MONITORINFO display{sizeof(display)};
    REQUIRE(GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&display));
    RECT bounds{};
    REQUIRE(GetWindowRect(h,&bounds) && EqualRect(&bounds,&display.rcMonitor));
    REQUIRE(app.active && app.serial==session && app.full);
    app.receive(frame);
    RUN(app.render.draw());
    RECT client{};
    GetClientRect(app.video,&client);
    RUN(Probe::pixel(app.render,client.right/2,client.bottom/2,255,0,0));
    app.scan(false);
    REQUIRE(app.missing && !app.full && !app.active && !app.visible && !IsWindowVisible(app.video));
    REQUIRE(!IsWindowEnabled(app.buttons[playId]) && app.current()<0);
    DestroyWindow(h);
    puts("PASS synthetic preview, fullscreen, missing source and return to idle");
    return S_OK;
}

HRESULT checkDxgiNv12(HWND hwnd) {
    REQUIRE(SetWindowPos(hwnd,nullptr,0,0,320,180,SWP_NOZORDER|SWP_NOACTIVATE));
    Renderer r;
    RUN(r.initDevice(hwnd));
    if (r.warp) { puts("SKIP DXGI NV12 test on WARP"); return S_OK; }
    Layout l{Format::NV12,1920,1080,1920,16./9,false,true,1088};
    RUN(r.configure(l));
    RUN(r.setView(View::Whole,false,0));
    D3D11_TEXTURE2D_DESC td{};
    td.Width=1920; td.Height=1088; td.MipLevels=1; td.ArraySize=2;
    td.Format=DXGI_FORMAT_NV12; td.SampleDesc.Count=1;
    td.Usage=D3D11_USAGE_DEFAULT; td.BindFlags=D3D11_BIND_DECODER;
    ComPtr<ID3D11Texture2D> gpuTex, stageTex;
    if (FAILED(Probe::device(r)->CreateTexture2D(&td,nullptr,&gpuTex))) {
        td.BindFlags=0;
        RUN(Probe::device(r)->CreateTexture2D(&td,nullptr,&gpuTex));
    }
    td.ArraySize=1; td.Usage=D3D11_USAGE_STAGING; td.BindFlags=0; td.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    RUN(Probe::device(r)->CreateTexture2D(&td,nullptr,&stageTex));
    D3D11_MAPPED_SUBRESOURCE map{};
    RUN(Probe::context(r)->Map(stageTex.Get(),0,D3D11_MAP_WRITE,0,&map));
    // Rows 1080..1087 hold neutral gray (Y=128) like Intel HW M-JPEG MFT padding and must be cropped out.
    for (UINT y=0; y<1088; ++y)
        memset(static_cast<BYTE*>(map.pData)+size_t(y)*map.RowPitch, y<540 ? 173 : y<1080 ? 63 : 128, 1920);
    BYTE* uv=static_cast<BYTE*>(map.pData)+size_t(1088)*map.RowPitch;
    for (UINT y=0; y<544; ++y) {
        BYTE* row=uv+size_t(y)*map.RowPitch;
        for (UINT x=0; x<1920; x+=2) {
            row[x]=y<270 ? 42 : y<540 ? 102 : 128;
            row[x+1]=y<270 ? 26 : y<540 ? 240 : 128;
        }
    }
    Probe::context(r)->Unmap(stageTex.Get(),0);
    Probe::context(r)->CopySubresourceRegion(gpuTex.Get(),1,0,0,0,stageTex.Get(),0,nullptr);
    ComPtr<IMFMediaBuffer> buf;
    RUN(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D),gpuTex.Get(),1,FALSE,&buf));
    ComPtr<IMFSample> sample;
    RUN(MFCreateSample(&sample));
    RUN(sample->AddBuffer(buf.Get()));
    RUN(r.upload(sample.Get()));
    REQUIRE(r.usingDxgi());
    for (Filter f : {Filter::Original, Filter::Text, Filter::Sharp}) {
        r.setFilter(f);
        RUN(r.draw());
        RUN(Probe::pixel(r,160,40,0,255,0));
        RUN(Probe::pixel(r,160,178,255,0,0));
    }
    // Verify CPU fallback respects physical bufH=1088 and clears usingDxgi().
    vector<BYTE> cpu(size_t(1920)*1088*3/2,128);
    memset(cpu.data(),16,size_t(1920)*1080);
    ComPtr<IMFSample> cs;
    RUN(makeSample(cpu,&cs));
    RUN(r.upload(cs.Get()));
    REQUIRE(!r.usingDxgi());
    RUN(r.draw());
    RUN(Probe::pixel(r,160,90,0,0,0));
    r.reset();
    puts("PASS zero-copy DXGI NV12 1920x1088->1920x1080, all 3 filters, CPU bufH fallback");
    return S_OK;
}

HRESULT tests(HWND hwnd, const wchar_t* file) {
    vector<Device> list;
    RUN(enumerate(list));
    printf("Video sources: %zu (no activation)\n", list.size());
    RUN(checkAudio(list));
    vector<Mode> modes{{1920,1080,5,1,&kinds[0],{}},{1280,720,30000,1001,&kinds[7],{}},
                       {1280,720,30,1,&kinds[0],{}}};
    REQUIRE(chooseMode(modes,L"") == 2 && chooseMode(modes,modes[0].key()) == 0);
    REQUIRE(chooseMode({},L"") == -1);
    modes.pop_back();
    REQUIRE(chooseMode(modes,L"") == 1);
    auto a = fit(1280,800,16./9);
    auto b = fit(1920,1080,4./3);
    REQUIRE(a.top == 40 && a.bottom == 760 && b.left == 240 && b.right == 1680);
    puts("PASS mode selection, aspect ratio");
    Settings settings;
    settings.load();
    REQUIRE(!settings.file.empty());
    // The test executable lives in build/. Never overwrite existing settings.
    if (GetFileAttributesW(settings.file.c_str()) == INVALID_FILE_ATTRIBUTES) {
        settings.path=LR"(\\?\usb#vid_test&pid_test#instance)";
        settings.mode=modes[1].key();
        settings.play=true;
        settings.fullscreen=true;
        REQUIRE(settings.view==View::Whole);
        settings.view=View::Desktop;
        settings.portraitTurn=2;
        REQUIRE(settings.save());
        Settings restored;
        restored.load();
        REQUIRE(restored.audioEnabled);
        settings.audioEnabled=false;
        REQUIRE(settings.save());
        restored.load();
        REQUIRE(!restored.audioEnabled);
        for (auto value : {L"0bad",L"-1",L"1",L"2"}) {
            REQUIRE(WritePrivateProfileStringW(L"Audio",L"Enabled",value,settings.file.c_str()));
            restored.load();
            REQUIRE(restored.audioEnabled);
        }
        REQUIRE(WritePrivateProfileStringW(L"Audio",L"Enabled",nullptr,settings.file.c_str()));
        restored.load();
        REQUIRE(restored.audioEnabled);
        settings.audioEnabled=true;
        puts("PASS saved audio preference, invalid values and pre-1.4.1 INI");
        REQUIRE(restored.path==settings.path && restored.mode==settings.mode && restored.play && restored.fullscreen);
        REQUIRE(restored.view==View::Desktop && restored.portraitTurn==2);
        REQUIRE(WritePrivateProfileStringW(L"Video",L"Filter",nullptr,settings.file.c_str()));
        restored.load();
        REQUIRE(restored.filter==Filter::Original && restored.mode==settings.mode && restored.play);
        REQUIRE(restored.view==View::Desktop && restored.portraitTurn==2 && restored.fullscreen);
        for (auto filter : {Filter::Text,Filter::Sharp,Filter::Original}) {
            settings.filter=filter;
            REQUIRE(settings.save());
            restored.load();
            REQUIRE(restored.filter==filter && restored.path==settings.path && restored.mode==settings.mode);
            REQUIRE(GetPrivateProfileIntW(L"Video",L"Filter",99,settings.file.c_str())==UINT(filter)+1);
        }
        for (auto invalid : {L"0",L"4",L"3broken",L"-1"}) {
            REQUIRE(WritePrivateProfileStringW(L"Video",L"Filter",invalid,settings.file.c_str()));
            restored.load();
            REQUIRE(restored.filter==Filter::Original);
        }
        puts("PASS 1.2.0 INI, all three filter preferences and invalid values");
        REQUIRE(WritePrivateProfileStringW(L"Video",L"View",L"2",settings.file.c_str()));
        restored.load();
        REQUIRE(restored.view==View::Desktop && restored.mode==settings.mode && restored.path==settings.path);
        REQUIRE(restored.save());
        REQUIRE(GetPrivateProfileIntW(L"Video",L"View",99,settings.file.c_str())==1);
        REQUIRE(WritePrivateProfileStringW(L"Video",L"View",L"999",settings.file.c_str()));
        restored.load();
        REQUIRE(restored.view==View::Whole);
        REQUIRE(WritePrivateProfileStringW(L"Video",L"View",nullptr,settings.file.c_str()));
        restored.load();
        REQUIRE(restored.view==View::Whole && restored.mode==settings.mode && restored.fullscreen);
        REQUIRE(DeleteFileW(settings.file.c_str()));
        puts("PASS portable settings round trip");
    }
    RUN(checkRender(hwnd));
    RUN(checkDxgiNv12(hwnd));
    RUN(checkDesktop(hwnd));
    RUN(checkText(hwnd));
    if (file) RUN(checkFile(hwnd,file));
    RUN(checkPreview());
    return S_OK;
}

int wmain(int argc, wchar_t** argv) {
    SetProcessDPIAware();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)) || FAILED(MFStartup(MF_VERSION))) return 1;
    HWND hwnd = CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,160,120,nullptr,nullptr,nullptr,nullptr);
    HRESULT hr = hwnd ? tests(hwnd, argc>1 ? argv[1] : nullptr) : E_FAIL;
    DestroyWindow(hwnd);
    MFShutdown();
    CoUninitialize();
    return FAILED(hr);
}
