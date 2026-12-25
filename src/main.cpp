#include "capture.h"
#include "render.h"
#include "settings.h"
#include <dbt.h>
#include "audio.h"

namespace {
constexpr COLORREF canvas = RGB(13, 18, 26), bar = RGB(23, 31, 43), button = RGB(36, 47, 62),
    ink = RGB(237, 243, 249), muted = RGB(161, 179, 197), accent = RGB(85, 223, 195);
constexpr int deviceId = 1, modeId = 2, playId = 3, refreshId = 4, fullId = 5, viewId = 6, actionId = 7;
constexpr int soundId = 8;
constexpr UINT retryTimer = 1, statsTimer = 2, cursorTimer = 3;
constexpr DWORD normalStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
constexpr UINT initMessage = WM_APP + 2;
int dpi = 96;
int px(int n) { return MulDiv(n, dpi, 96); }
HFONT font(int size, bool bold = false, bool icon = false) {
    return CreateFontW(-px(size),0,0,0,bold ? FW_SEMIBOLD : FW_NORMAL,FALSE,FALSE,FALSE,
        DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,
        icon ? L"Segoe MDL2 Assets" : L"Segoe UI");
}
void fill(HDC dc, RECT r, COLORREF c) {
    SetDCBrushColor(dc,c);
    FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void box(HDC dc, RECT r, COLORREF c, int radius) {
    auto pen = SelectObject(dc,GetStockObject(NULL_PEN));
    auto brush = SelectObject(dc,GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc,c);
    RoundRect(dc,r.left,r.top,r.right+1,r.bottom+1,px(radius),px(radius));
    SelectObject(dc,brush); SelectObject(dc,pen);
}
void label(HDC dc, RECT r, const wstring& text, HFONT f, COLORREF color, UINT align = DT_CENTER) {
    auto old = SelectObject(dc,f);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,color);
    DrawTextW(dc,text.c_str(),-1,&r,align|DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
    SelectObject(dc,old);
}
wstring escape(const wstring& value) {
    wstring out;
    for (auto c : value) {
        if (c == L'&') out += L'&';
        out += c;
    }
    return out;
}

struct App {
    HWND window{}, video{}, buttons[soundId+1]{};
    HFONT body{}, strong{}, heading{}, icons{}, largeIcon{};
    HDEVNOTIFY notice{};
    WINDOWPLACEMENT placement{sizeof(placement)};
    bool portrait{}, full{}, mouseHidden{}, active{}, visible{}, missing{}, autoResume{}, retry{}, menu{}, closed{};
    bool saveFailed{};
    UINT serial{}, count{};
    ULONGLONG lastFrame{}, lastStats{}, lastRetry{};
    Capture capture;
    audio::Monitor sound;
    bool playingAudio{};
    Renderer render;
    vector<Device> devices;
    vector<Mode> modes;
    Settings saved;
    wstring path, key, title, hint, stats;
    int selected = -1;

    int current() const {
        for (size_t i=0; i<devices.size(); ++i)
            if (!_wcsicmp(devices[i].path.c_str(),path.c_str())) return int(i);
        return -1;
    }
    int header() const { return full ? 0 : px(62); }
    void create() {
        body = font(14); strong = font(14,true); heading = font(24,true);
        icons = font(17,false,true); largeIcon = font(38,false,true);
        video = CreateWindowW(L"HDMIPreview",L"",WS_CHILD,0,0,1,1,window,nullptr,GetModuleHandleW(nullptr),nullptr);
        const wchar_t* names[] = {L"",L"Устройство (D)",L"Формат (M)",L"Пуск / Стоп",L"Обновить (F5)",
                                  L"Во весь экран (F11)",L"Масштаб (Z)",L"Выбрать устройство",L"Звук (A)"};
        for (int i=1; i<=soundId; ++i) {
            buttons[i] = CreateWindowW(L"BUTTON",names[i],WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
                0,0,1,1,window,reinterpret_cast<HMENU>(INT_PTR(i)),GetModuleHandleW(nullptr),nullptr);
        }
        DEV_BROADCAST_DEVICEINTERFACE_W db{};
        db.dbcc_size = sizeof(db);
        db.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        db.dbcc_classguid = {0x65e8773d,0x8f56,0x11d0,{0xa3,0xb9,0x00,0xa0,0xc9,0x22,0x31,0x96}}; // KSCATEGORY_CAPTURE
        notice = RegisterDeviceNotificationW(window,&db,DEVICE_NOTIFY_WINDOW_HANDLE);
        saved.load();
        updateTitle();
        syncDisplay(false);
        path = saved.path; key = saved.mode; autoResume = saved.play;
        title = L"Поиск устройств…";
        arrange();
        PostMessageW(window,initMessage,0,0);
    }
    void arrange() {
        RECT r{};
        GetClientRect(window,&r);
        const int w = r.right, h = r.bottom, top = header(), mid = (h+top)/2;
        if (!w || !h) return;
        MoveWindow(video,0,top,w,std::max(1,h-top),TRUE);
        const int fixed = px(12+8+8+120+8+110+8+78+8+40+8+40+12+88);
        const int avail = std::max(px(120),w-fixed);
        int x = px(12), modeWidth = std::min(px(300),avail * 57 / 100);
        int widths[] = {0,avail-modeWidth,modeWidth,px(78),px(40),px(40),px(120),0,px(110)};
        for (int i : {deviceId,modeId,viewId,soundId,playId,refreshId,fullId}) {
            if (i==playId) x += px(88);
            MoveWindow(buttons[i],x,px(11),widths[i],px(40),FALSE);
            ShowWindow(buttons[i],full ? SW_HIDE : SW_SHOWNA);
            x += widths[i]+px(8);
        }
        MoveWindow(buttons[actionId],(w-px(218))/2,mid+px(56),px(218),px(42),FALSE);
        ShowWindow(buttons[actionId],!active && !full ? SW_SHOWNA : SW_HIDE);
        EnableWindow(buttons[modeId],!modes.empty());
        EnableWindow(buttons[playId],current() >= 0);
        RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    }

    void paint(HDC dc) {
        RECT r{};
        GetClientRect(window,&r);
        int w=r.right, h=r.bottom, top=header(), mid=(h+top)/2;
        if (!full) {
            fill(dc,{0,0,w,top},bar);
            int right=w-px(194);
            label(dc,{right-px(88),0,right,top},stats.empty() ? L"—" : stats,body,visible ? accent : muted);
        }
        if (visible) return;
        fill(dc,{0,top,w,h},canvas);
        box(dc,{w/2-px(34),mid-px(102),w/2+px(34),mid-px(34)},RGB(25,49,53),30);
        label(dc,{0,mid-px(102),w,mid-px(34)},L"\uE7F4",largeIcon,accent);
        label(dc,{px(12),mid-px(22),w-px(12),mid+px(12)},title,heading,ink);
        label(dc,{px(10),mid+px(16),w-px(10),mid+px(42)},hint,body,muted);
        if (!full && h > px(360))
            label(dc,{0,h-px(42),w,h-px(8)},L"F5   Обновить       •       F11   Во весь экран       •       Esc   Вернуться",body,muted);
    }

    void drawButton(const DRAWITEMSTRUCT& d) {
        RECT r=d.rcItem;
        const int id=d.CtlID;
        const bool disabled=(d.itemState&ODS_DISABLED)!=0, down=(d.itemState&ODS_SELECTED)!=0;
        fill(d.hDC,r,id==actionId ? canvas : bar);
        COLORREF bg = down ? RGB(50,72,88) : button;
        if (id==actionId) bg = down ? RGB(55,186,164) : accent;
        box(d.hDC,r,bg,12);
        COLORREF color = disabled ? RGB(125,142,161) : ink;
        if (id==deviceId || id==modeId || id==viewId) {
            int idx=current();
            wstring text=id==viewId ? (saved.view==View::Whole ? L"Весь кадр" : portrait ? L"10:16" : L"16:10")
                : id==deviceId ? (idx<0 ? L"Устройство" : devices[idx].name)
                : (selected<0 ? L"Формат видео" : modes[selected].label());
            if (id==viewId && saved.view!=View::Whole) color=accent;
            label(d.hDC,{px(13),0,r.right-px(30),r.bottom},text,body,color,DT_LEFT);
            label(d.hDC,{r.right-px(30),0,r.right-px(5),r.bottom},L"\uE70D",icons,muted);
        } else if (id==actionId) {
            label(d.hDC,r,devices.empty() ? L"Обновить список" :
                current()<0 ? L"Выбрать устройство" : L"Начать просмотр",strong,canvas);
        } else if (id==soundId) {
            label(d.hDC,r,!saved.audioEnabled ? L"Звук выкл" :
                  active && !playingAudio ? L"Звук …" : L"Звук вкл",strong,playingAudio ? accent : color);
        } else if (id==playId) {
            label(d.hDC,r,active ? L"Стоп" : L"Пуск",strong,color);
        } else label(d.hDC,r,id==refreshId ? L"\uE72C" : L"\uE740",icons,color);
        if (d.itemState&ODS_FOCUS) {
            InflateRect(&r,-px(4),-px(4));
            DrawFocusRect(d.hDC,&r);
        }
    }

    void syncDisplay(bool resizeFull) {
        MONITORINFO m{sizeof(m)};
        if (!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&m)) return;
        const RECT r=m.rcMonitor;
        const bool vertical=(r.bottom-r.top) > (r.right-r.left);
        if (portrait!=vertical) {
            portrait=vertical;
            if (active) {
                HRESULT hr=render.setView(saved.view,portrait,saved.portraitTurn);
                if (FAILED(hr)) { error(hr,L"Ошибка масштаба"); return; }
                InvalidateRect(video,nullptr,FALSE);
            }
            InvalidateRect(buttons[viewId],nullptr,FALSE);
        }
        if (full && resizeFull)
            SetWindowPos(window,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED|SWP_NOACTIVATE);
    }
    void fullscreen(bool enable) {
        if (full == enable) return;
        full=enable;
        if (full) {
            GetWindowPlacement(window,&placement);
            SetWindowLongW(window,GWL_STYLE,WS_VISIBLE|WS_POPUP|WS_CLIPCHILDREN);
            syncDisplay(true);
            SetTimer(window,cursorTimer,1800,nullptr);
        } else {
            KillTimer(window,cursorTimer);
            mouseHidden=false;
            SetCursor(LoadCursorW(nullptr,IDC_ARROW));
            SetWindowLongW(window,GWL_STYLE,normalStyle|WS_VISIBLE);
            SetWindowPlacement(window,&placement);
            SetWindowPos(window,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER);
        }
        arrange();
        SetFocus(window);
    }

    Filter displayedFilter() const { return active ? render.currentFilter() : saved.filter; }
    void updateTitle() {
        wstring s=L"HDMI Monitor   •   ";
        s+=displayedFilter()==Filter::Sharp ? L"3  Резкость" :
           displayedFilter()==Filter::Text ? L"2  Текст" : L"1  Оригинал";
        if (active && !render.canSharpen()) s+=L"   •   Для фильтров 2 и 3 нужны NV12 и GPU";
        else s+=L"   •   1 / 2 / 3";
        if (saveFailed) s+=L"   •   Не удалось сохранить настройки";
        SetWindowTextW(window,s.c_str());
    }
    void setFilter(Filter next) {
        if (active && next!=Filter::Original && !render.canSharpen()) return;
        saved.filter=next;
        if (active) render.setFilter(next);
        storeSettings();
        InvalidateRect(video,nullptr,FALSE);
    }
    void storeSettings() {
        saveFailed=!saved.save();
        updateTitle();
    }
    void halt() {
        ++serial;
        active=visible=false;
        KillTimer(window,statsTimer);
        SetThreadExecutionState(ES_CONTINUOUS);
        ShowWindow(video,SW_HIDE);
        stats.clear();
        sound.close();
        playingAudio=false;
        capture.close();
        render.reset();
        if (!closed) updateTitle();
    }
    void idle(const wstring& a, const wstring& b) {
        title=a; hint=b;
        fullscreen(false);
        arrange();
    }
    void error(HRESULT hr, const wchar_t* reason) {
        // A fast unplug/replug can finish before the debounced device scan.
        const auto now=GetTickCount64();
        retry=visible && (!lastRetry || now-lastRetry > 15000);
        if (retry) lastRetry=now;
        halt();
        wchar_t code[40];
        swprintf_s(code,L"  (0x%08lX)",hr);
        idle(wstring(reason)+code,hr==E_ACCESSDENIED ?
            L"Разрешите классическим приложениям доступ к камере в параметрах Windows." :
            L"Проверьте USB, закройте другие программы захвата и выберите формат заново.");
        SetTimer(window,retryTimer,750,nullptr);
    }
    void begin() {
        if (current()<0) return;
        halt();
        autoResume=true;
        retry=false;
        missing=false;
        title=L"Подключение…"; hint=L"Ожидание первого кадра";
        modes.clear(); selected=-1;
        active=true;
        arrange();
        UpdateWindow(window);
        HRESULT hr=render.initDevice(video);
        if (FAILED(hr)) { error(hr,L"Ошибка Direct3D"); return; }
        hr=capture.open(path,modes,render.rawDevice(),true);
        if (FAILED(hr)) { modes.clear(); error(hr,L"Не удалось открыть устройство"); return; }
        selected=chooseMode(modes,key);
        Layout layout{};
        hr=capture.start(modes,modes[selected],window,serial,layout);
        if (FAILED(hr) && capture.isHwAttempt()) {
            const wstring savedKey=modes[selected].key();
            hr=capture.open(path,modes,nullptr,false);
            if (SUCCEEDED(hr)) {
                selected=chooseMode(modes,savedKey);
                hr=capture.start(modes[selected],window,serial,layout);
            }
        }
        if (FAILED(hr)) { error(hr,L"Формат недоступен"); return; }
        hr=render.configure(layout);
        if (SUCCEEDED(hr)) hr=render.setView(saved.view,portrait,saved.portraitTurn);
        if (FAILED(hr)) { error(hr,L"Ошибка Direct3D"); return; }
        if (saved.audioEnabled) sound.start(path);
        render.setFilter(saved.filter);
        updateTitle();
        lastFrame=lastStats=GetTickCount64();
        count=0;
        SetTimer(window,statsTimer,1000,nullptr);
        arrange();
    }
    void stop() {
        halt();
        autoResume=retry=false;
        saved.play=false;
        storeSettings();
        idle(L"Просмотр остановлен",L"Нажмите «Пуск» или пробел, чтобы продолжить.");
    }
    void scan(bool force) {
        vector<Device> list;
        HRESULT hr=enumerate(list);
        if (FAILED(hr)) {
            if (!active) idle(L"Не удалось получить список устройств",L"Повторите поиск клавишей F5.");
            return;
        }
        devices.swap(list);
        if (current()<0) {
            if (active) halt();
            modes.clear(); selected=-1;
            missing=!path.empty();
            if (missing) idle(L"Устройство отключено",L"Подключите карту снова или выберите другое устройство.");
            else if (devices.empty()) idle(L"Нет устройств захвата",L"Подключите USB-карту видеозахвата и HDMI-источник.");
            else idle(L"Выберите источник видео",L"Подключите HDMI-источник к USB-карте и выберите её в списке.");
        } else if (autoResume && (force || missing || retry)) {
            const bool restore = (missing || retry) && saved.fullscreen && saved.path==path;
            begin();
            if (active && restore) fullscreen(true);
        } else {
            missing=false;
            if (!active && !autoResume) idle(L"Просмотр остановлен",L"Нажмите «Пуск» или пробел, чтобы продолжить.");
        }
        arrange();
    }
    void receive(Update u) {
        if (FAILED(u.status)) {
            u.sample.Reset();
            error(u.status,L"Захват прерван");
            return;
        }
        if (u.changed) {
            Layout l{};
            HRESULT hr=capture.layout(l);
            if (SUCCEEDED(hr) && !capture.matchesActive()) hr=MF_E_INVALIDMEDIATYPE;
            if (SUCCEEDED(hr)) hr=render.configure(l);
            if (FAILED(hr)) { u.sample.Reset(); error(hr,L"Формат изменился"); return; }
            render.setFilter(saved.filter);
            updateTitle();
        }
        if (!u.sample) return;
        lastFrame=GetTickCount64();
        if (IsIconic(window)) return;
        HRESULT hr=render.upload(u.sample.Get());
        u.sample.Reset();
        if (FAILED(hr)) { error(hr,L"Ошибка чтения кадра"); return; }
        if (!visible) {
            visible=true;
            ShowWindow(video,SW_SHOWNA);
            SetThreadExecutionState(ES_CONTINUOUS|ES_DISPLAY_REQUIRED);
            key=modes[selected].key();
            saved.path=path; saved.mode=key; saved.play=true; saved.fullscreen=full;
            storeSettings();
        }
        hr=render.present();
        if (FAILED(hr)) error(hr,L"Ошибка вывода");
        else if (hr==S_OK) ++count;
    }
    void tick() {
        if (!active) return;
        const ULONGLONG now=GetTickCount64();
        if (now-lastFrame > (visible ? 5000u : 10000u)) {
            error(HRESULT_FROM_WIN32(ERROR_TIMEOUT),L"Нет кадров");
            return;
        }
        if (now<=lastStats) return;
        stats=(render.warp ? L"CPU " : render.usingDxgi() ? L"HW " : L"") + std::to_wstring((count*1000ull+(now-lastStats)/2)/(now-lastStats)) + L" fps";
        count=0; lastStats=now;
        if (playingAudio!=sound.playing()) {
            playingAudio=sound.playing();
            InvalidateRect(buttons[soundId],nullptr,FALSE);
        }
        if (!full) {
            RECT r{};
            GetClientRect(window,&r);
            r.right-=px(194); r.left=r.right-px(88); r.bottom=header();
            InvalidateRect(window,&r,FALSE);
        }
    }

    void changeView(View next) {
        if (active) {
            HRESULT hr=render.setView(next,portrait,saved.portraitTurn);
            if (FAILED(hr)) { error(hr,L"Ошибка масштаба"); return; }
            InvalidateRect(video,nullptr,FALSE);
        }
        saved.view=next;
        InvalidateRect(buttons[viewId],nullptr,FALSE);
        storeSettings();
    }

    int popupIndex(HMENU popup, int id) {
        RECT r{};
        GetWindowRect(full ? window : buttons[id],&r);
        menu=true;
        int index=TrackPopupMenu(popup,TPM_RETURNCMD|TPM_NONOTIFY|TPM_LEFTALIGN,r.left,
            full ? r.top : r.bottom+px(3),0,window,nullptr)-1;
        menu=false;
        DestroyMenu(popup);
        return closed ? -1 : index;
    }
    void selectView() {
        if (menu) return;
        HMENU popup=CreatePopupMenu();
        if (!popup) return;
        const wchar_t* viewOptions[] = {L"Весь кадр — исходные пропорции",
            portrait ? L"10:16 — убрать поля" : L"16:10 — убрать боковые поля"};
        for (UINT i=0; i<ARRAYSIZE(viewOptions); ++i)
            AppendMenuW(popup,MF_STRING|(i==UINT(saved.view) ? MF_CHECKED : 0),i+1,viewOptions[i]);
        AppendMenuW(popup,MF_SEPARATOR,0,nullptr);
        const wchar_t* filters[]={L"Оригинал\t1",L"Текст\t2",L"Резкость\t3"};
        for (UINT i=0; i<ARRAYSIZE(filters); ++i)
            AppendMenuW(popup,MF_STRING|(i==UINT(displayedFilter()) ? MF_CHECKED : 0)|
                (i && active && !render.canSharpen() ? MF_GRAYED : 0),i+3,filters[i]);
        int index=popupIndex(popup,viewId);
        if (index>=2 && index<=4) { setFilter(Filter(index-2)); return; }
        if (index>=0 && UINT(index)<ARRAYSIZE(viewOptions)) changeView(View(index));
    }
    void select(bool device) {
        if (menu) return;
        if (device) scan(false);
        if ((device && devices.empty()) || (!device && modes.empty())) return;
        HMENU popup=CreatePopupMenu();
        if (!popup) return;
        vector<Device> sources=devices;
        vector<Mode> formats=modes;
        wstring oldPath=path;
        int n=device ? int(sources.size()) : int(formats.size());
        for (int i=0; i<n; ++i) {
            wstring text=device ? std::to_wstring(i+1)+L".   "+escape(sources[i].name) : formats[i].label();
            AppendMenuW(popup,MF_STRING|(i==(device ? current() : selected) ? MF_CHECKED : 0),i+1,text.c_str());
        }
        int index=popupIndex(popup,device ? deviceId : modeId);
        if (index<0 || index>=n) return;
        if (device) {
            const wstring& next=sources[index].path;
            if (next!=path) {
                halt();
                modes.clear(); selected=-1;
                path=next; key=path==saved.path ? saved.mode : L"";
            }
        } else {
            if (path!=oldPath) return;
            key=formats[index].key();
        }
        if (current()>=0) begin();
        else scan(false);
    }
    void command(int id) {
        SetFocus(window);
        switch (id) {
        case actionId:
            if (devices.empty()) scan(true);
            else if (current()<0) select(true);
            else begin();
            break;
        case deviceId: select(true); break;
        case modeId: select(false); break;
        case viewId: selectView(); break;
        case soundId:
            saved.audioEnabled=!saved.audioEnabled;
            if (active && saved.audioEnabled) sound.start(path);
            else sound.close();
            playingAudio=false;
            InvalidateRect(buttons[soundId],nullptr,FALSE);
            storeSettings();
            break;
        case playId:
            if (active) stop();
            else if (current()>=0) begin();
            else select(true);
            break;
        case refreshId: scan(true); break;
        case fullId:
            fullscreen(!full);
            if (active) { saved.fullscreen=full; storeSettings(); }
            break;
        }
    }
    void destroy() {
        closed=true;
        halt();
        modes.clear();
        if (notice) UnregisterDeviceNotification(notice);
        for (auto f : {body,strong,heading,icons,largeIcon}) DeleteObject(f);
        PostQuitMessage(0);
    }
} app;

LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg==WM_NCCREATE && !(GetWindowLongW(hwnd,GWL_STYLE)&WS_CHILD)) app.window=hwnd;
    bool child=hwnd!=app.window;
    switch (msg) {
    case WM_CREATE:
        if (!child) app.create();
        return 0;
    case WM_GETMINMAXINFO:
        if (!child && !app.full) {
            auto info=reinterpret_cast<MINMAXINFO*>(l);
            info->ptMinTrackSize={px(700),px(350)};
            return 0;
        }
        break;
    case WM_MOVE:
    case WM_DISPLAYCHANGE:
        if (!child && app.video && !app.closed) app.syncDisplay(msg==WM_DISPLAYCHANGE);
        break;
    case WM_SIZE:
        if (!child && app.visible)
            SetThreadExecutionState(w==SIZE_MINIMIZED ? ES_CONTINUOUS : (ES_CONTINUOUS|ES_DISPLAY_REQUIRED));
        if (!child && app.video && w!=SIZE_MINIMIZED) app.arrange();
        if (child) InvalidateRect(hwnd,nullptr,FALSE);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT p{};
        HDC dc=BeginPaint(hwnd,&p);
        if (child) {
            if (app.visible) app.render.present();
        } else app.paint(dc);
        EndPaint(hwnd,&p);
        return 0;
    }
    case WM_DRAWITEM:
        app.drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
        return TRUE;
    case WM_COMMAND:
        if (HIWORD(w)==BN_CLICKED) app.command(LOWORD(w));
        return 0;
    case WM_LBUTTONDBLCLK:
        app.command(fullId);
        return 0;
    case WM_RBUTTONUP:
        if (app.full) app.command(fullId);
        else app.select(true);
        return 0;
    case WM_MOUSEMOVE:
        if (app.full) {
            app.mouseHidden=false;
            SetCursor(LoadCursorW(nullptr,IDC_ARROW));
            SetTimer(app.window,cursorTimer,1800,nullptr);
        }
        break;
    case WM_SETCURSOR:
        if (app.mouseHidden && LOWORD(l)==HTCLIENT) { SetCursor(nullptr); return TRUE; }
        break;
    case initMessage:
        app.scan(true);
        if (app.active && app.saved.fullscreen) app.fullscreen(true);
        return 0;
    case frameMessage:
        if (app.active && w==app.serial) app.receive(app.capture.take());
        return 0;
    case WM_DEVICECHANGE:
        if (w==DBT_DEVICEARRIVAL || w==DBT_DEVICEREMOVECOMPLETE || w==DBT_DEVNODES_CHANGED)
            SetTimer(hwnd,retryTimer,650,nullptr);
        return TRUE;
    case WM_TIMER:
        if (w==statsTimer) app.tick();
        if (w==retryTimer) { KillTimer(hwnd,w); app.scan(false); }
        if (w==cursorTimer) {
            KillTimer(hwnd,w);
            if (GetForegroundWindow()==hwnd && app.full && !app.menu) {
                app.mouseHidden=true; SetCursor(nullptr);
            }
        }
        return 0;
    case WM_DESTROY:
        if (!child) app.destroy();
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

HWND createWindow(HINSTANCE instance) {
    SetProcessDPIAware();
    HDC dc=GetDC(nullptr);
    dpi=GetDeviceCaps(dc,LOGPIXELSX); ReleaseDC(nullptr,dc);
    WNDCLASSW cls{};
    cls.hInstance=instance;
    cls.lpszClassName=L"HDMIMonitor";
    cls.lpfnWndProc=procedure;
    cls.style=CS_DBLCLKS|CS_HREDRAW|CS_VREDRAW;
    cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if (!RegisterClassW(&cls)) return nullptr;
    cls.lpszClassName=L"HDMIPreview";
    if (!RegisterClassW(&cls)) return nullptr;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    dpi=std::min({dpi, MulDiv(work.right-work.left,96,700), MulDiv(work.bottom-work.top,96,350)});
    const int w=std::min(px(1000),int(work.right-work.left));
    const int h=std::min(px(650),int(work.bottom-work.top));
    return CreateWindowW(L"HDMIMonitor",L"HDMI Monitor",normalStyle,
        (work.left+work.right-w)/2,(work.top+work.bottom-h)/2,w,h,nullptr,nullptr,instance,nullptr);
}

int run(HINSTANCE instance, int show) {
    HWND hwnd=createWindow(instance);
    if (!hwnd || !app.video) return 1;
    ShowWindow(hwnd,show);
    UpdateWindow(hwnd);
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        if (msg.message==WM_KEYDOWN) {
            int id=0;
            switch (msg.wParam) {
            case VK_F11: id=fullId; break;
            case VK_ESCAPE: if (app.full) id=fullId; break;
            case VK_F5: id=refreshId; break;
            case 'D': id=deviceId; break;
            case 'M': id=modeId; break;
            case 'A': id=soundId; break;
            case 'T':
            case '1':
            case '2':
            case '3':
                if (!(msg.lParam & (1L<<30)))
                    app.setFilter(msg.wParam=='T' ?
                        (app.displayedFilter()==Filter::Original ? Filter::Text : Filter::Original) :
                        Filter(msg.wParam-'1'));
                continue;
            case 'R':
                if (!(msg.lParam & (1L<<30)) && app.portrait && app.saved.view==View::Desktop) {
                    app.saved.portraitTurn=(app.saved.portraitTurn+1)%3;
                    app.changeView(app.saved.view);
                }
                continue;
            case 'Z':
                if (!(msg.lParam & (1L<<30)))
                    app.changeView(app.saved.view==View::Whole ? View::Desktop : View::Whole);
                continue;
            case VK_TAB: {
                HWND next=GetNextDlgTabItem(hwnd,GetFocus(),GetKeyState(VK_SHIFT)<0);
                if (next) SetFocus(next);
                continue;
            }
            case VK_RETURN:
            case VK_SPACE:
                id=msg.hwnd==hwnd ? playId : GetDlgCtrlID(msg.hwnd);
                break;
            }
            if (id) {
                if (!(msg.lParam & (1L<<30))) app.command(id);
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 1;
    HRESULT hr=MFStartup(MF_VERSION);
    int status=1;
    if (SUCCEEDED(hr)) {
        status=run(instance,show);
        MFShutdown();
    } else MessageBoxW(nullptr,L"Не удалось запустить Media Foundation.",L"HDMI Monitor",MB_ICONERROR);
    CoUninitialize();
    return status;
}
