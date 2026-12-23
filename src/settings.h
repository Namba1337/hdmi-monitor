#pragma once
#include "video.h"

struct Settings {
    wstring file, path, mode;
    bool play{}, fullscreen{};
    bool audioEnabled=true;
    View view = View::Whole;
    Filter filter = Filter::Original;
    UINT portraitTurn{}; // 0 upright, 1 clockwise, 2 counterclockwise
    void load() {
        wchar_t buf[4096]{};
        DWORD n = GetModuleFileNameW(nullptr, buf, ARRAYSIZE(buf));
        if (!n || n >= ARRAYSIZE(buf)) return;
        file = wstring(buf);
        file.resize(file.find_last_of(L'\\') + 1);
        file += L"HDMIMonitor.ini";
        GetPrivateProfileStringW(L"Audio", L"Enabled", L"1", buf, ARRAYSIZE(buf), file.c_str());
        audioEnabled=wcscmp(buf,L"0")!=0;
        GetPrivateProfileStringW(L"Video", L"Device", L"", buf, ARRAYSIZE(buf), file.c_str());
        path = buf;
        GetPrivateProfileStringW(L"Video", L"Mode", L"", buf, ARRAYSIZE(buf), file.c_str());
        mode = buf;
        play = GetPrivateProfileIntW(L"Video", L"Play", 0, file.c_str()) != 0;
        fullscreen = GetPrivateProfileIntW(L"Video", L"Fullscreen", 0, file.c_str()) != 0;
        const UINT v = GetPrivateProfileIntW(L"Video", L"View", 0, file.c_str());
        // Version 1.1 stored 2 for the retired fixed crop. Keep the desktop intent.
        view = (v == 1 || v == 2) ? View::Desktop : View::Whole;
        const UINT turn = GetPrivateProfileIntW(L"Video", L"PortraitTurn", 0, file.c_str());
        portraitTurn = turn <= 2 ? turn : 0;
        // The INI uses the same numbers as the keyboard shortcuts.
        GetPrivateProfileStringW(L"Video", L"Filter", L"1", buf, ARRAYSIZE(buf), file.c_str());
        filter = !wcscmp(buf,L"3") ? Filter::Sharp : !wcscmp(buf,L"2") ? Filter::Text : Filter::Original;
    }
    bool save() const {
        if (file.empty() || !WritePrivateProfileStringW(L"Video",L"View",
            std::to_wstring(UINT(view)).c_str(),file.c_str())) return false;
        if (!WritePrivateProfileStringW(L"Video",L"PortraitTurn",
            std::to_wstring(portraitTurn).c_str(),file.c_str())) return false;
        if (!WritePrivateProfileStringW(L"Video",L"Filter",
            std::to_wstring(UINT(filter)+1).c_str(),file.c_str())) return false;
        if (!WritePrivateProfileStringW(L"Audio",L"Enabled",audioEnabled ? L"1" : L"0",file.c_str())) return false;
        if (path.empty()) return true;
        return WritePrivateProfileStringW(L"Video",L"Device",path.c_str(),file.c_str()) &&
               WritePrivateProfileStringW(L"Video",L"Mode",mode.c_str(),file.c_str()) &&
               WritePrivateProfileStringW(L"Video",L"Play",play ? L"1" : L"0",file.c_str()) &&
               WritePrivateProfileStringW(L"Video",L"Fullscreen",fullscreen ? L"1" : L"0",file.c_str());
    }
};
