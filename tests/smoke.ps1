$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class MonitorTest {
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int l,t,r,b; }
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr key, IntPtr l);
    [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int index);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out Rect r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
'@
[void][MonitorTest]::SetProcessDPIAware()
$folder = Join-Path $PSScriptRoot ("..\build\smoke-" + [guid]::NewGuid().ToString('N'))
[void](New-Item -ItemType Directory -Path $folder)
Copy-Item -LiteralPath "$PSScriptRoot\..\release\HDMIMonitor.exe" -Destination $folder
function Send-TestKey([int]$key) {
    if (![MonitorTest]::PostMessage($window,256,[IntPtr]$key,[IntPtr]::Zero)) { throw 'PostMessage failed' }
    Start-Sleep -Milliseconds 400
}
function Confirm-Window([bool]$full) {
    $caption = [MonitorTest]::GetWindowLong($window,-16) -band 0xC00000
    $toolbar = [MonitorTest]::IsWindowVisible([MonitorTest]::GetDlgItem($window,1))
    if ($process.HasExited -or !$process.Responding -or ($full -eq $toolbar) -or ($full -eq [bool]$caption)) { throw "Window state incorrect, full=$full" }
}
function Confirm-Filter([int]$expected) {
    $process.Refresh()
    if ($process.MainWindowTitle -notmatch "Monitor\s+\S+\s+$expected\s") {
        throw "Unexpected filter title: $($process.MainWindowTitle)"
    }
}
function Save-TestWindow([string]$name) {
    $rect = New-Object MonitorTest+Rect
    [void][MonitorTest]::GetWindowRect($window,[ref]$rect)
    $img = New-Object Drawing.Bitmap ($rect.r-$rect.l),($rect.b-$rect.t)
    $graphics = [Drawing.Graphics]::FromImage($img)
    $dc = $graphics.GetHdc()
    $ok = [MonitorTest]::PrintWindow($window,$dc,2)
    $graphics.ReleaseHdc($dc)
    if ($ok) { $img.Save("$PSScriptRoot\..\build\$name.png",[Drawing.Imaging.ImageFormat]::Png) }
    $graphics.Dispose()
    $img.Dispose()
}
foreach ($state in 'first','restored','legacy','missing') {
    if ($state -eq 'legacy') {
        Set-Content -LiteralPath "$folder\HDMIMonitor.ini" -Encoding ASCII -Value "[Video]`r`nView=2`r`nMode=1920x1080-30-1-NV12"
    }
    if ($state -eq 'missing') {
        Set-Content -LiteralPath "$folder\HDMIMonitor.ini" -Encoding ASCII -Value "[Video]$([Environment]::NewLine)Device=absent-test-device$([Environment]::NewLine)Play=1"
    }
    $process = Start-Process -FilePath "$folder\HDMIMonitor.exe" -PassThru
    try {
        if (!$process.WaitForInputIdle(7000)) {throw 'Startup timeout'}
        Start-Sleep -Milliseconds 800
        $process.Refresh()
        $window = $process.MainWindowHandle
        if (!$window.ToInt64()) {throw 'No main window'}
        Confirm-Window $false
        $sound = [MonitorTest]::GetDlgItem($window,8)
        if (!$sound.ToInt64() -or ![MonitorTest]::IsWindowVisible($sound)) {throw 'Sound button missing'}
        if ([MonitorTest]::IsWindowEnabled([MonitorTest]::GetDlgItem($window,3))) {throw 'Unexpected selection'}
        if ($state -eq 'restored') { Confirm-Filter 3 } else { Confirm-Filter 1 }
        Save-TestWindow $state
        if ($state -eq 'first') {
            if (![MonitorTest]::PostMessage($window,273,[IntPtr]8,[IntPtr]::Zero)) { throw 'Audio click failed' }
            Start-Sleep -Milliseconds 400
        }
        Send-TestKey 116
        Send-TestKey 122
        Confirm-Window $true
        if ([MonitorTest]::IsWindowVisible($sound)) {throw 'Sound button in fullscreen'}
        if ($state -eq 'restored') { Send-TestKey 65 }
        Send-TestKey 49
        Confirm-Filter 1
        Send-TestKey 84
        Confirm-Filter 2
        Send-TestKey 84
        Confirm-Filter 1
        Send-TestKey 50
        Confirm-Filter 2
        Send-TestKey 51
        Confirm-Filter 3
        Send-TestKey 90
        $enabled=if ($state -eq 'first') {0} else {1}
        if (!(Select-String -LiteralPath "$folder\HDMIMonitor.ini" -Pattern "^Enabled=$enabled$" -Quiet)) {
            throw "Unexpected saved sound preference in $state"
        }
        if (!(Select-String -LiteralPath "$folder\HDMIMonitor.ini" -Pattern '^Filter=3$' -Quiet)) {
            throw 'Filter lost on view change'
        }
        $expected = if ($state -in 'restored','legacy') { 0 } else { 1 }
        if (!(Select-String -LiteralPath "$folder\HDMIMonitor.ini" -Pattern "^View=$expected$" -Quiet)) {
            throw "Unexpected view after Z in $state"
        }
        if ($state -eq 'legacy') {
            Send-TestKey 90
            if (!(Select-String -LiteralPath "$folder\HDMIMonitor.ini" -Pattern '^View=1$' -Quiet)) {
                throw 'Failed to restore desktop view'
            }
        }
        Send-TestKey 27
        Confirm-Window $false
    } finally {
        if (!$process.HasExited) { [void]$process.CloseMainWindow() }
        if (!$process.WaitForExit(5000)) {throw 'Shutdown timeout'}
    }
    if ($process.ExitCode -ne 0) {throw "Exit code $($process.ExitCode)"}
    Write-Output "PASS $state / F5 / F11 / 1/2/3/T / Z / Esc / clean exit"
}
Remove-Item -LiteralPath "$folder\HDMIMonitor.ini","$folder\HDMIMonitor.exe"
Remove-Item -LiteralPath $folder
