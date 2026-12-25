#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mfreadwrite.h>
#include <wrl.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
using std::wstring;
using std::vector;
#define CHECK_HR(expr) do { HRESULT result_ = (expr); if (FAILED(result_)) return result_; } while (0)

enum class Format { Invalid, YUY2, UYVY, NV12, RGB32, I420, YV12, MJPG, H264 };

struct Kind { GUID id; Format format; const wchar_t* name; };
inline const Kind kinds[] = {
    { MFVideoFormat_YUY2, Format::YUY2, L"YUY2" },
    { MFVideoFormat_UYVY, Format::UYVY, L"UYVY" },
    { MFVideoFormat_NV12, Format::NV12, L"NV12" },
    { MFVideoFormat_RGB32, Format::RGB32, L"RGB32" },
    { MFVideoFormat_I420, Format::I420, L"I420" },
    { MFVideoFormat_IYUV, Format::I420, L"IYUV" },
    { MFVideoFormat_YV12, Format::YV12, L"YV12" },
    { MFVideoFormat_MJPG, Format::MJPG, L"MJPG" },
    { MFVideoFormat_H264, Format::H264, L"H.264" },
};

struct Mode {
    UINT w{}, h{}, num{}, den{};
    const Kind* kind{};
    ComPtr<IMFMediaType> type;
    double fps() const { return double(num) / den; }
    wstring label() const {
        wchar_t buf[100];
        swprintf_s(buf, L"%u × %u    %.*f к/с    %s", w, h, num % den ? 2 : 0, fps(), kind->name);
        return buf;
    }
    wstring key() const {
        wchar_t buf[100];
        swprintf_s(buf, L"%ux%u-%u-%u-%s", w, h, num, den, kind->name);
        return buf;
    }
};

inline bool describe(IMFMediaType* type, Mode& m) {
    GUID id{};
    if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &id)) ||
        FAILED(MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &m.w, &m.h)) ||
        !m.w || !m.h || m.w > 8192 || m.h > 8192) return false;
    for (auto& k : kinds) if (id == k.id) {
        if (k.format != Format::RGB32 && (m.w & 1)) return false;
        if ((k.format == Format::NV12 || k.format == Format::I420 ||
             k.format == Format::YV12) && (m.h & 1)) return false;
        m.kind = &k;
        m.type = type;
        return true;
    }
    return false;
}

inline int chooseMode(const vector<Mode>& modes, const wstring& saved) {
    int selected = -1;
    double best = 1e30;
    for (size_t i = 0; i < modes.size(); ++i) {
        auto& m = modes[i];
        if (m.key() == saved) return int(i);
        // Prefer 720p30, avoid 5/10 fps raw modes common with USB 2.0.
        const auto f = m.kind->format;
        const double cost = std::abs(std::log2(double(m.h) / 720)) +
            .45 * std::abs(std::log2(double(m.w) / 1280)) +
            std::max(0., 29.97 - m.fps()) * .15 + std::max(0., m.fps() - 30.) * .006 +
            (f == Format::H264 ? 1.5 : f == Format::MJPG ? .2 : 0.);
        if (cost < best) { best = cost; selected = int(i); }
    }
    return selected;
}

struct Layout {
    Format format{};
    UINT w{}, h{};
    LONG stride{};
    double aspect{};
    bool full{}, bt709{};
    UINT bufH{}; // Physical height when a hardware decoder pads NV12 vertically (e.g. 1088 for 1080).

    HRESULT read(IMFMediaType* type) {
        Mode m;
        if (!describe(type, m) || m.kind->format >= Format::MJPG) return MF_E_INVALIDMEDIATYPE;
        format = m.kind->format;
        w = m.w; h = m.h;
        UINT x{}, y{};
        MFGetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, &x, &y);
        aspect = double(w) / h;
        if (x && y) aspect *= double(x) / y;
        full = MFGetAttributeUINT32(type, MF_MT_VIDEO_NOMINAL_RANGE, 0) == MFNominalRange_0_255;
        bt709 = MFGetAttributeUINT32(type, MF_MT_YUV_MATRIX,
            h >= 720 ? MFVideoTransferMatrix_BT709 : MFVideoTransferMatrix_BT601) == MFVideoTransferMatrix_BT709;
        UINT32 value{};
        if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &value))) stride = LONG(value);
        else if (FAILED(MFGetStrideForBitmapInfoHeader(m.kind->id.Data1, w, &stride))) {
            stride = format == Format::RGB32 ? -LONG(w * 4) :
                     format == Format::YUY2 || format == Format::UYVY ? LONG(w * 2) : LONG(w);
        }
        return S_OK;
    }
};

enum class View : UINT { Whole = 0, Desktop = 1 };
enum class Filter : UINT { Original, Text, Sharp };

struct Region {
    double aspect;
    float width, height; // Normalized, centered source rectangle.
};

inline Region region(const Layout& l, View view, bool portrait) {
    const double desktop = portrait ? 10./16 : 16./10;
    // Keep the original landscape behavior for narrower, unpadded sources.
    if (view == View::Whole || (!portrait && l.aspect <= desktop))
        return {l.aspect, 1.f, 1.f};
    return {desktop, float(std::min(1.,desktop / l.aspect)), float(std::min(1.,l.aspect / desktop))};
}

inline RECT fit(UINT w, UINT h, double aspect) {
    LONG x = LONG(w), y = LONG(h);
    if (w > h * aspect) x = std::max(1L, LONG(std::round(h * aspect)));
    else y = std::max(1L, LONG(std::round(w / aspect)));
    LONG l = (LONG(w) - x) / 2, t = (LONG(h) - y) / 2;
    return { l, t, l + x, t + y };
}
