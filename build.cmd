@echo off
setlocal
cd /d "%~dp0"
set "VS="
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
for /f "usebackq tokens=*" %%i in (`vswhere.exe -latest -products * -version "[17.0,18.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo Install VS 2022 Build Tools with MSVC x86/x64 and the Windows SDK. & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 10.0.26100.0 -vcvars_ver=14.44 || exit /b 1
if not exist build mkdir build
if not exist release mkdir release
pushd build || exit /b 1
fxc /nologo /O3 /WX /T vs_4_0 /E vs /Fh vs.h /Vn vertexCode ..\src\video.hlsl || exit /b 1
fxc /nologo /O3 /WX /T ps_4_0 /E ps /Fh ps.h /Vn pixelCode ..\src\video.hlsl || exit /b 1
fxc /nologo /O3 /WX /T ps_4_0 /E psText /Fh textps.h /Vn textCode ..\src\text.hlsl || exit /b 1
fxc /nologo /O3 /WX /T ps_4_0 /E psText /D SHARP=1 /Fh sharpps.h /Vn sharpCode ..\src\text.hlsl || exit /b 1
set "FLAGS=/nologo /std:c++17 /permissive- /utf-8 /EHsc /O2 /MT /W4 /WX /DNDEBUG /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /I. /I..\src"
set "LIBS=user32.lib gdi32.lib ole32.lib mf.lib mfplat.lib mfreadwrite.lib mfuuid.lib d3d11.lib dxgi.lib cfgmgr32.lib"
set "LINKFLAGS=/WX /MACHINE:X86 /OPT:REF /OPT:ICF /INCREMENTAL:NO /DYNAMICBASE /NXCOMPAT /Brepro"
if /i "%~1"=="test" (
    cl %FLAGS% /DMONITOR_TEST ..\tests\test.cpp %LIBS% /link %LINKFLAGS% /SUBSYSTEM:CONSOLE /OUT:test.exe || exit /b 1
    test.exe %2 || exit /b 1
) else (
    rc /nologo /fo app.res ..\src\app.rc || exit /b 1
    cl %FLAGS% ..\src\main.cpp app.res %LIBS% /link %LINKFLAGS% /SUBSYSTEM:WINDOWS,6.02 /OUT:..\release\HDMIMonitor.exe || exit /b 1
)
popd
exit /b 0
