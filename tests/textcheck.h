// Simulate the recommended portrait desktop and two possible capture layouts.
HRESULT checkText(HWND hwnd) {
    constexpr int sw=1080, sh=1728, ow=1200, oh=1920;
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    auto& header=info.bmiHeader;
    header.biSize=sizeof(header); header.biPlanes=1; header.biBitCount=32;
    header.biWidth=sw; header.biHeight=-sh;
    void* bits{};
    HBITMAP image=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    REQUIRE(image && bits);
    auto previous=SelectObject(dc,image);
    RECT bounds{0,0,sw,sh};
    fill(dc,bounds,RGB(20,20,20));
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,RGB(225,225,225));
    const wchar_t* line=L"PS> git diff --stat   0O 1Il | [] {} () :: == !=  /foo/bar.txt  8B5S";
    for (int i=0;i<3;++i) {
        auto face=CreateFontW(-14-i*2,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,FIXED_PITCH,L"Consolas");
        auto old=SelectObject(dc,face);
        REQUIRE(TextOutW(dc,12,10+26*i,line,int(wcslen(line))));
        SelectObject(dc,old);
        DeleteObject(face);
    }
    GdiFlush();
    vector<BYTE> source(sw*sh);
    for (int i=0;i<sw*sh;++i) source[i]=static_cast<BYTE*>(bits)[4*i];
    SelectObject(dc,previous);
    DeleteObject(image); DeleteDC(dc);
    REQUIRE(SetWindowPos(hwnd,nullptr,0,0,ow,oh,SWP_NOZORDER|SWP_NOACTIVATE));
    Layout layout{Format::NV12,1920,1080,1920,16./9,false,true};
    Renderer r;
    RUN(r.open(hwnd,layout,View::Desktop,true,0));
    if (r.warp) {
        puts("SKIP hardware text diagnostics on WARP");
        r.reset();
        REQUIRE(SetWindowPos(hwnd,nullptr,0,0,160,120,SWP_NOZORDER|SWP_NOACTIVATE));
        return S_OK;
    }
    REQUIRE(r.canSharpen());
    constexpr int width=880,height=103;
    for (int turn=0;turn<2;++turn) {
        const int tw=turn ? 1080 : 675, th=turn ? 1728 : 1080;
        vector<BYTE> nv(1920*1080*3/2,128);
        std::fill_n(nv.begin(),1920*1080,BYTE(16));
        for (int y=0;y<th;++y) for (int x=0;x<tw;++x) {
            // Box resampling. All coordinates here refer to pixel boundaries.
            const double x0=double(x*sw)/tw,x1=double((x+1)*sw)/tw;
            const double y0=double(y*sh)/th,y1=double((y+1)*sh)/th;
            double sum=0;
            for (int j=int(y0);j<y1;++j) for (int i=int(x0);i<x1;++i) {
                double weight=(std::min(x1,i+1.)-std::max(x0,double(i)))*
                              (std::min(y1,j+1.)-std::max(y0,double(j)));
                sum+=source[j*sw+i]*weight;
            }
            int offset=turn ? (1079-x)*1920+96+y : y*1920+622+x;
            nv[offset]=BYTE(std::round(16.+219./255*sum/((x1-x0)*(y1-y0))));
        }
        ComPtr<IMFSample> s;
        RUN(makeSample(nv,&s));
        RUN(r.upload(s.Get()));
        s.Reset();
        RUN(r.setView(View::Desktop,true,turn));
        vector<BYTE> baseline;
        double gradient[4]{};
        for (int pass=0;pass<4;++pass) {
            r.setFilter(Filter(pass%3));
            RUN(r.draw());
            RUN(Probe::inspect(r,[&](auto at, UINT w, UINT h)->HRESULT {
                REQUIRE(w==ow && h==oh);
                vector<BYTE> gray(width*height);
                for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
                    const BYTE* p=at(x,y);
                    int idx=y*width+x;
                    REQUIRE(p[0]==p[1] && p[1]==p[2]);
                    gray[idx]=p[0];
                    if (x && y) gradient[pass]+=abs(gray[idx]-gray[idx-1])+abs(gray[idx]-gray[idx-width]);
                    if (pass==1) REQUIRE(abs(gray[idx]-baseline[idx])<=90);
                    if (pass==2) REQUIRE(abs(gray[idx]-baseline[idx])<=17);
                }
                if (pass==0) baseline=gray;
                if (pass==3) REQUIRE(gray==baseline);
                return S_OK;
            }));
        }
        REQUIRE(gradient[0]>0 && gradient[1]>gradient[0] && gradient[2]>gradient[0]);
        printf("PASS text %dx%d: gray edge sums %g / %g / %g, A/B/C/A identical baseline\n",
               tw,th,gradient[0],gradient[1],gradient[2]);
    }
    r.reset();
    REQUIRE(SetWindowPos(hwnd,nullptr,0,0,160,120,SWP_NOZORDER|SWP_NOACTIVATE));
    return S_OK;
}
