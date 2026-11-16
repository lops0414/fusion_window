# IME candidate-window probe: full-screen screenshots (A: first input, B: another input).
#
# Evidence chain (all from the app's own logs, no guessing):
#   1. FUSION_INPUT_TRACE gives inputRect / emailRect in SCREEN pixels (from layout).
#   2. Real click (SetCursorPos + mouse_event) on the rect center; UpdateFocused line proves focus.
#   3. Ctrl+Space turns Microsoft Pinyin on; keybd_event types "nihao" without committing.
#   4. FULL-SCREEN screenshot (CopyFromScreen over the primary screen) while the candidate window shows.
#   5. Repeat at the second input, second full-screen screenshot; compare candidate positions.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\ime_candidate_probe.ps1

param(
    [string]$Exe = "build\Release\ui_input_test.exe",
    [string]$Text = "nihao"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $root "artifacts\record"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$logDir = Join-Path $root "artifacts\tsf_probe"
New-Item -ItemType Directory -Force -Path $logDir | Out-Null

$tsfLog = Join-Path $logDir "ime.tsf.log"
$focusLog = Join-Path $logDir "ime.focus.log"
$inputTrace = Join-Path $logDir "ime.input.log"
$shotA = Join-Path $outDir "ime_candidate_A.png"
$shotB = Join-Path $outDir "ime_candidate_B.png"
foreach ($f in @($tsfLog, $focusLog, $inputTrace, $shotA, $shotB)) {
    if (Test-Path $f) { Remove-Item $f -Force }
}

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class I {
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
    public delegate bool EnumProc(IntPtr h, IntPtr p);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetClassNameW(IntPtr h, System.Text.StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern int GetWindowTextW(IntPtr h, System.Text.StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("imm32.dll")] public static extern IntPtr ImmGetContext(IntPtr h);
    [DllImport("imm32.dll")] public static extern bool ImmSetOpenStatus(IntPtr c, bool open);
    [DllImport("imm32.dll")] public static extern bool ImmSetConversionStatus(IntPtr c, uint conv, uint sentence);
    [DllImport("imm32.dll")] public static extern bool ImmGetConversionStatus(IntPtr c, out uint conv, out uint sentence);
    [DllImport("imm32.dll")] public static extern bool ImmReleaseContext(IntPtr h, IntPtr c);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L; public int T; public int R; public int B; }
}
"@
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

[void][I]::SetProcessDpiAwarenessContext([IntPtr](-4))
$env:FUSION_TSF_LOG = $tsfLog
$env:FUSION_HOST_INPUT_TRACE = $focusLog
$env:FUSION_INPUT_TRACE = $inputTrace

$scan = @{ 'a' = 0x1E; 'b' = 0x30; 'c' = 0x2E; 'd' = 0x20; 'e' = 0x12; 'f' = 0x21; 'g' = 0x22; 'h' = 0x23;
    'i' = 0x17; 'j' = 0x24; 'k' = 0x25; 'l' = 0x26; 'm' = 0x32; 'n' = 0x31; 'o' = 0x18; 'p' = 0x19;
    'q' = 0x10; 'r' = 0x13; 's' = 0x1F; 't' = 0x14; 'u' = 0x16; 'v' = 0x2F; 'w' = 0x11; 'x' = 0x2D;
    'y' = 0x15; 'z' = 0x2C }

function Send-Text([string]$s) {
    foreach ($ch in $s.ToCharArray()) {
        $key = [string]$ch
        if ($scan.ContainsKey($key)) {
            $vk = [byte]([char]::ToUpper([char]$key))
            [I]::keybd_event($vk, [byte]$scan[$key], 0, [IntPtr]::Zero)
            Start-Sleep -Milliseconds 45
            [I]::keybd_event($vk, [byte]$scan[$key], 2, [IntPtr]::Zero)
            Start-Sleep -Milliseconds 140
        }
    }
}

function Tap([int]$vk) {
    [I]::keybd_event([byte]$vk, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 50
    [I]::keybd_event([byte]$vk, 0, 2, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 150
}

function Capture-FullScreen([string]$path) {
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
    $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    "screenshot=$path ($($b.Width)x$($b.Height))"
}

# Dump every visible top-level window (class/title/rect). The IME candidate window is a
# separate top-level window, so this is how we get its position numerically (not by eyeballing).
function Dump-Windows([string]$note) {
    "windows[$note]:"
    $cb = [I+EnumProc] {
        param($h, $p)
        if ([I]::IsWindowVisible($h)) {
            $cls = New-Object System.Text.StringBuilder 256
            [void][I]::GetClassNameW($h, $cls, 256)
            $txt = New-Object System.Text.StringBuilder 256
            [void][I]::GetWindowTextW($h, $txt, 256)
            $r = New-Object I+RECT
            [void][I]::GetWindowRect($h, [ref]$r)
            $w = $r.R - $r.L
            $hh = $r.B - $r.T
            $c = $cls.ToString()
            if (($c -notmatch '^(Progman|WorkerW|Shell_TrayWnd|TrayNotifyWnd|Windows\.UI\.Core\.CoreWindow|ApplicationFrameWindow)') -and ($w -gt 4) -and ($hh -gt 4)) {
                "  win class=$c title=$($txt.ToString()) rect=($($r.L),$($r.T),$($r.R),$($r.B)) size=$($w)x$hh"
            }
        }
        return $true
    }
    [void][I]::EnumWindows($cb, [IntPtr]::Zero)
}

# Enable Chinese conversion mode on the target window's IME context.
# This only turns the IME on (open status + native mode); the actual composition is
# still produced by real keybd_event keystrokes.
function Enable-ChineseIme($h) {
    $himc = [I]::ImmGetContext($h)
    if ($himc -eq [IntPtr]::Zero) { return "imeContext=0" }
    [void][I]::ImmSetOpenStatus($himc, $true)
    [void][I]::ImmSetConversionStatus($himc, 0x0001, 0x0000)
    $conv = [uint32]0
    $sent = [uint32]0
    [void][I]::ImmGetConversionStatus($himc, [ref]$conv, [ref]$sent)
    [void][I]::ImmReleaseContext($h, $himc)
    return ("imeContext=1 open=1 conv=0x{0:X}" -f $conv)
}

function Click-Rect($rect) {    $cx = [int](($rect[0] + $rect[2]) / 2)
    $cy = [int](($rect[1] + $rect[3]) / 2)
    [I]::SetCursorPos($cx, $cy)
    Start-Sleep -Milliseconds 120
    [I]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 60
    [I]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 400
    return @($cx, $cy)
}

$proc = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
$rectA = $null
$rectB = $null
$deadline = (Get-Date).AddMilliseconds(25000)
while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 150
    if (Test-Path $inputTrace) {
        $lines = Get-Content $inputTrace -ErrorAction SilentlyContinue
        $hw = $lines | Where-Object { $_ -match '^hwnd=' } | Select-Object -Last 1
        $ra = $lines | Where-Object { $_ -match '^inputRect=' } | Select-Object -Last 1
        $rb = $lines | Where-Object { $_ -match '^emailRect=' } | Select-Object -Last 1
        if ($hw -and $ra -and $rb) {
            $hwnd = [IntPtr][Convert]::ToInt64(([regex]::Match($hw, '^hwnd=(\S+)').Groups[1].Value), 16)
            $ma = [regex]::Match($ra, '^inputRect=\((-?\d+),(-?\d+),(-?\d+),(-?\d+)\)')
            $mb = [regex]::Match($rb, '^emailRect=\((-?\d+),(-?\d+),(-?\d+),(-?\d+)\)')
            $rectA = @([int]$ma.Groups[1].Value, [int]$ma.Groups[2].Value, [int]$ma.Groups[3].Value, [int]$ma.Groups[4].Value)
            $rectB = @([int]$mb.Groups[1].Value, [int]$mb.Groups[2].Value, [int]$mb.Groups[3].Value, [int]$mb.Groups[4].Value)
            break
        }
    }
    if ($proc.HasExited) { break }
}
if (($hwnd -eq [IntPtr]::Zero) -or ($rectA -eq $null) -or ($rectB -eq $null)) {
    "FAIL no rects (exited=$($proc.HasExited))"
    if (-not $proc.HasExited) { $proc.Kill() }
    exit 1
}
"inputRect=($($rectA -join ',')) emailRect=($($rectB -join ',')) hwnd=$hwnd"

for ($i = 0; $i -lt 20; ++$i) {
    [void][I]::SetForegroundWindow($hwnd)
    Start-Sleep -Milliseconds 100
    if ([I]::GetForegroundWindow() -eq $hwnd) { break }
}
"foreground=$([int]([I]::GetForegroundWindow() -eq $hwnd))"

$pid2 = [uint32]0
$targetThread = [I]::GetWindowThreadProcessId($hwnd, [ref]$pid2)
$selfThread = [I]::GetCurrentThreadId()
[void][I]::AttachThreadInput($selfThread, $targetThread, $true)
[void][I]::SetForegroundWindow($hwnd)

# ---- A: first input ----
$clickA = Click-Rect $rectA
"clickA=($($clickA -join ',')) focusIsHwnd=$([int]([I]::GetFocus() -eq $hwnd))"
Start-Sleep -Milliseconds 300
# Turn the IME on in Chinese (native) mode, then let REAL keystrokes do the composition.
"imeA: $(Enable-ChineseIme $hwnd)"
Start-Sleep -Milliseconds 400
Send-Text $Text
Start-Sleep -Milliseconds 800
Dump-Windows "A"; Capture-FullScreen $shotA
"tsfLogAfterA:"
if (Test-Path $tsfLog) { Get-Content $tsfLog | Select-String -Pattern "GetTextExt|OnStartComposition|OnUpdateComposition|SetText" | Select-Object -Last 8 }

# Commit / cancel the composition, then move to the second input.
Tap 0x1B
Start-Sleep -Milliseconds 300

# ---- B: email input ----
$clickB = Click-Rect $rectB
"clickB=($($clickB -join ','))"
Start-Sleep -Milliseconds 300
Send-Text $Text
Start-Sleep -Milliseconds 800
Dump-Windows "B"; Capture-FullScreen $shotB
"tsfLogAfterB:"
if (Test-Path $tsfLog) { Get-Content $tsfLog | Select-String -Pattern "GetTextExt|OnStartComposition|OnUpdateComposition|SetText" | Select-Object -Last 8 }

# ---- C: same input, IME switched to English (Shift) -> plain ascii typing must still work ----
Tap 0x10
Start-Sleep -Milliseconds 400
Tap 0x1B
Start-Sleep -Milliseconds 200
Send-Text "abc"
Start-Sleep -Milliseconds 700
"englishTraceTail:"
if (Test-Path $inputTrace) { Get-Content $inputTrace | Select-Object -Last 2 }

[void][I]::AttachThreadInput($selfThread, $targetThread, $false)

$closeWatch = [System.Diagnostics.Stopwatch]::StartNew()
[void][I]::PostMessageW($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
while ((-not $proc.HasExited) -and ($closeWatch.ElapsedMilliseconds -lt 2000)) { Start-Sleep -Milliseconds 50 }
"closeMs=$($closeWatch.ElapsedMilliseconds)"

"--- FOCUS ---"
if (Test-Path $focusLog) { Get-Content $focusLog | Select-String -Pattern "UpdateFocused" }
"--- TSF (GetTextExt only) ---"
if (Test-Path $tsfLog) { Get-Content $tsfLog | Select-String -Pattern "GetTextExt" }
"--- INPUT TRACE (tail) ---"
if (Test-Path $inputTrace) { Get-Content $inputTrace | Select-Object -Last 3 }
