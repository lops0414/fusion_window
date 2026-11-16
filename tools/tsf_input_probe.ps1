# TSF typing / candidate-window real-input probe (R6: only SetForegroundWindow, no window resize/move).
#
# Steps (each one leaves log evidence; a missing step means "not verified"):
#   1. Read the input control's SCREEN rect from the process's own FUSION_INPUT_TRACE
#      (inputRect=l,t,r,b, derived from layout - never guessed), plus its hwnd.
#   2. SetCursorPos to the rect center + mouse_event left down/up.
#   3. Prove "click -> focus": UpdateFocused line from FUSION_HOST_INPUT_TRACE + BindTextInput from FUSION_TSF_LOG.
#   4. keybd_event real keystrokes (default abc; with -Ime press Ctrl+Space first, then type).
#   5. PrintWindow screenshot (candidate window / caret evidence), then WM_CLOSE.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\tsf_input_probe.ps1 -Exe build\Release\ui_input_test.exe -Tag input
#   powershell -ExecutionPolicy Bypass -File tools\tsf_input_probe.ps1 -Exe build\Release\ui_input_test.exe -Tag ime -Ime

param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$Tag = "probe",
    [string]$Text = "abc",
    [switch]$Ime,
    [switch]$ShiftFirst,
    [int]$WaitWindowMs = 20000,
    [int]$ClickDelayMs = 400,
    [int]$TypeDelayMs = 900
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $root "artifacts\tsf_probe"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$tsfLog = Join-Path $outDir "$Tag.tsf.log"
$focusLog = Join-Path $outDir "$Tag.focus.log"
$inputTrace = Join-Path $outDir "$Tag.input.log"
$shotPath = Join-Path $outDir "$Tag.png"
foreach ($f in @($tsfLog, $focusLog, $inputTrace, $shotPath)) {
    if (Test-Path $f) { Remove-Item $f -Force }
}

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class W {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint f, IntPtr e);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern IntPtr GetFocus();
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L; public int T; public int R; public int B; }
}
"@

[void][W]::SetProcessDpiAwarenessContext([IntPtr](-4))

# The app under test writes its evidence through these env vars (child inherits them).
$env:FUSION_TSF_LOG = $tsfLog
$env:FUSION_HOST_INPUT_TRACE = $focusLog
$env:FUSION_INPUT_TRACE = $inputTrace

$proc = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
$rect = $null
$deadline = (Get-Date).AddMilliseconds($WaitWindowMs)
while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 150
    if (Test-Path $inputTrace) {
        $lines = Get-Content $inputTrace -ErrorAction SilentlyContinue
        $hw = $lines | Where-Object { $_ -match '^hwnd=' } | Select-Object -Last 1
        $rc = $lines | Where-Object { $_ -match '^inputRect=' } | Select-Object -Last 1
        if ($hw -and $rc) {
            $hwnd = [IntPtr][Convert]::ToInt64(([regex]::Match($hw, '^hwnd=(\S+)').Groups[1].Value), 16)
            $m = [regex]::Match($rc, '^inputRect=\((-?\d+),(-?\d+),(-?\d+),(-?\d+)\)')
            $rect = @([int]$m.Groups[1].Value, [int]$m.Groups[2].Value, [int]$m.Groups[3].Value, [int]$m.Groups[4].Value)
            break
        }
    }
    if ($proc.HasExited) { break }
}
if (($hwnd -eq [IntPtr]::Zero) -or ($rect -eq $null)) {
    "FAIL no inputRect (exited=$($proc.HasExited))"
    if (-not $proc.HasExited) { $proc.Kill() }
    exit 1
}
$cx = [int](($rect[0] + $rect[2]) / 2)
$cy = [int](($rect[1] + $rect[3]) / 2)
"inputRect=($($rect[0]),$($rect[1]),$($rect[2]),$($rect[3])) hwnd=$hwnd click=($cx,$cy)"

# Foreground + keyboard focus (R6: SetForegroundWindow / AttachThreadInput + SetFocus only).
for ($i = 0; $i -lt 20; ++$i) {
    [void][W]::SetForegroundWindow($hwnd)
    Start-Sleep -Milliseconds 100
    if ([W]::GetForegroundWindow() -eq $hwnd) { break }
}
$fg = ([W]::GetForegroundWindow() -eq $hwnd)
"foreground=$([int]$fg)"

$targetPid = [uint32]0
$targetThread = [W]::GetWindowThreadProcessId($hwnd, [ref]$targetPid)
$selfThread = [W]::GetCurrentThreadId()
[void][W]::AttachThreadInput($selfThread, $targetThread, $true)
[void][W]::SetForegroundWindow($hwnd)
[void][W]::SetCursorPos($cx, $cy)
Start-Sleep -Milliseconds 120
[W]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 60
[W]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds $ClickDelayMs
"focusIsHwnd=$([int]([W]::GetFocus() -eq $hwnd))"

if ($ShiftFirst) {
    # Shift toggles Microsoft Pinyin to English mode (so plain ascii goes straight in).
    [W]::keybd_event(0x10, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 60
    [W]::keybd_event(0x10, 0, 2, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 500
}

if ($Ime) {
    # Ctrl+Space toggles Chinese/English (Microsoft Pinyin).
    [W]::keybd_event(0x11, 0, 0, [IntPtr]::Zero)
    [W]::keybd_event(0x20, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 80
    [W]::keybd_event(0x20, 0, 2, [IntPtr]::Zero)
    [W]::keybd_event(0x11, 0, 2, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 600
}

$scan = @{ 'a' = 0x1E; 'b' = 0x30; 'c' = 0x2E; 'd' = 0x20; 'e' = 0x12; 'f' = 0x21; 'g' = 0x22; 'h' = 0x23;    'i' = 0x17; 'j' = 0x24; 'k' = 0x25; 'l' = 0x26; 'm' = 0x32; 'n' = 0x31; 'o' = 0x18; 'p' = 0x19;
    'q' = 0x10; 'r' = 0x13; 's' = 0x1F; 't' = 0x14; 'u' = 0x16; 'v' = 0x2F; 'w' = 0x11; 'x' = 0x2D;
    'y' = 0x15; 'z' = 0x2C }
foreach ($ch in $Text.ToCharArray()) {
    $key = [string]$ch
    if ($scan.ContainsKey($key)) {
        $vk = [byte]([char]::ToUpper([char]$key))
        [W]::keybd_event($vk, [byte]$scan[$key], 0, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 40
        [W]::keybd_event($vk, [byte]$scan[$key], 2, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 120
    }
}
Start-Sleep -Milliseconds $TypeDelayMs
[void][W]::AttachThreadInput($selfThread, $targetThread, $false)

# Screenshot via PrintWindow (flags=2); never a full-screen grab.
if (-not $proc.HasExited) {
    Add-Type -AssemblyName System.Drawing
    $r = New-Object W+RECT
    [void][W]::GetWindowRect($hwnd, [ref]$r)
    $w = $r.R - $r.L
    $h = $r.B - $r.T
    if (($w -gt 0) -and ($h -gt 0)) {
        $bmp = New-Object System.Drawing.Bitmap $w, $h
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $hdc = $g.GetHdc()
        [void][W]::PrintWindow($hwnd, $hdc, 2)
        $g.ReleaseHdc($hdc)
        $g.Dispose()
        $bmp.Save($shotPath, [System.Drawing.Imaging.ImageFormat]::Png)
        $bmp.Dispose()
        "screenshot=$shotPath"
    }
}

# Teardown: WM_CLOSE first, kill only if it does not exit within 2s.
$closeWatch = [System.Diagnostics.Stopwatch]::StartNew()
[void][W]::PostMessageW($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
while ((-not $proc.HasExited) -and ($closeWatch.ElapsedMilliseconds -lt 2000)) { Start-Sleep -Milliseconds 50 }
$closeMs = $closeWatch.ElapsedMilliseconds
if (-not $proc.HasExited) { $proc.Kill(); $closeMs = -1 }
"closeMs=$closeMs"

"--- FUSION_HOST_INPUT_TRACE ---"
if (Test-Path $focusLog) { Get-Content $focusLog | Select-Object -Last 12 }
"--- FUSION_TSF_LOG ---"
if (Test-Path $tsfLog) { Get-Content $tsfLog | Select-Object -Last 40 }
"--- FUSION_INPUT_TRACE (tail) ---"
if (Test-Path $inputTrace) { Get-Content $inputTrace | Select-Object -Last 4 }
