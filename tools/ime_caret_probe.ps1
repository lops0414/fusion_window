# Generic IME caret probe for any app: click the Nth ImeTextInput control, type real keystrokes,
# capture a full-screen screenshot and the GetTextExt caret rect from FUSION_TSF_LOG.
#
# Control rects come from the framework's own FUSION_INPUT_RECT_TRACE dump (layout-derived,
# never guessed). IME must already be in Chinese mode (taskbar 中).
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\ime_caret_probe.ps1 -Exe build\Release\ui_gallery.exe -Tag gallery
#   powershell -ExecutionPolicy Bypass -File tools\ime_caret_probe.ps1 -Exe build\Release\ui_hello.exe -Tag hello

param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Tag,
    [int]$Index = 0,
    [string]$Text = "nihao",
    [switch]$NoShot
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$recDir = Join-Path $root "artifacts\record"
$logDir = Join-Path $root "artifacts\tsf_probe"
New-Item -ItemType Directory -Force -Path $recDir, $logDir | Out-Null

$tsfLog = Join-Path $logDir "$Tag.tsf.log"
$rectLog = Join-Path $logDir "$Tag.rect.log"
$shot = Join-Path $recDir ("ime_candidate_" + $Tag + ".png")
foreach ($f in @($tsfLog, $rectLog, $shot)) { if (Test-Path $f) { Remove-Item $f -Force } }

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class G {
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
}
"@
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

[void][G]::SetProcessDpiAwarenessContext([IntPtr](-4))
$env:FUSION_TSF_LOG = $tsfLog
$env:FUSION_INPUT_RECT_TRACE = $rectLog

$scan = @{ 'a' = 0x1E; 'b' = 0x30; 'c' = 0x2E; 'd' = 0x20; 'e' = 0x12; 'f' = 0x21; 'g' = 0x22; 'h' = 0x23;
    'i' = 0x17; 'j' = 0x24; 'k' = 0x25; 'l' = 0x26; 'm' = 0x32; 'n' = 0x31; 'o' = 0x18; 'p' = 0x19;
    'q' = 0x10; 'r' = 0x13; 's' = 0x1F; 't' = 0x14; 'u' = 0x16; 'v' = 0x2F; 'w' = 0x11; 'x' = 0x2D;
    'y' = 0x15; 'z' = 0x2C }

$proc = Start-Process -FilePath $Exe -PassThru
$rect = $null
$deadline = (Get-Date).AddMilliseconds(30000)
while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 200
    if (Test-Path $rectLog) {
        $rows = Get-Content $rectLog -ErrorAction SilentlyContinue | Where-Object { $_ -match '^imeInput rect=' } |
            Select-Object -Unique
        if ($rows.Count -gt $Index) {
            $m = [regex]::Match($rows[$Index], 'rect=\((-?\d+),(-?\d+),(-?\d+),(-?\d+)\)')
            $rect = @([int]$m.Groups[1].Value, [int]$m.Groups[2].Value, [int]$m.Groups[3].Value, [int]$m.Groups[4].Value)
            break
        }
    }
    if ($proc.HasExited) { break }
}
if ($rect -eq $null) {
    "FAIL no imeInput rect (exited=$($proc.HasExited))"
    if (-not $proc.HasExited) { $proc.Kill() }
    exit 1
}
$hwnd = [IntPtr]0
$all = Get-Process -Id $proc.Id
$hwnd = $all.MainWindowHandle
"imeInput=($($rect -join ',')) hwnd=$hwnd"

for ($i = 0; $i -lt 20; ++$i) {
    [void][G]::SetForegroundWindow($hwnd)
    Start-Sleep -Milliseconds 100
    if ([G]::GetForegroundWindow() -eq $hwnd) { break }
}
"foreground=$([int]([G]::GetForegroundWindow() -eq $hwnd))"

$pid2 = [uint32]0
$targetThread = [G]::GetWindowThreadProcessId($hwnd, [ref]$pid2)
$selfThread = [G]::GetCurrentThreadId()
[void][G]::AttachThreadInput($selfThread, $targetThread, $true)
[void][G]::SetForegroundWindow($hwnd)

$cx = [int](($rect[0] + $rect[2]) / 2)
$cy = [int](($rect[1] + $rect[3]) / 2)
[void][G]::SetCursorPos($cx, $cy)
Start-Sleep -Milliseconds 150
[G]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 60
[G]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
"click=($cx,$cy) focusIsHwnd=$([int]([G]::GetFocus() -eq $hwnd))"

foreach ($ch in $Text.ToCharArray()) {
    $key = [string]$ch
    if ($scan.ContainsKey($key)) {
        $vk = [byte]([char]::ToUpper([char]$key))
        [G]::keybd_event($vk, [byte]$scan[$key], 0, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 45
        [G]::keybd_event($vk, [byte]$scan[$key], 2, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 140
    }
}
Start-Sleep -Milliseconds 900

if (-not $NoShot) {
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
    $g.Dispose()
    $bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    "screenshot=$shot"
}

[void][G]::keybd_event(0x1B, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 80
[void][G]::keybd_event(0x1B, 0, 2, [IntPtr]::Zero)
Start-Sleep -Milliseconds 200
[void][G]::AttachThreadInput($selfThread, $targetThread, $false)

$watch = [System.Diagnostics.Stopwatch]::StartNew()
[void][G]::PostMessageW($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
while ((-not $proc.HasExited) -and ($watch.ElapsedMilliseconds -lt 3000)) { Start-Sleep -Milliseconds 50 }
"closeMs=$($watch.ElapsedMilliseconds)"
if (-not $proc.HasExited) { $proc.Kill() }

"--- GetTextExt / composition ---"
if (Test-Path $tsfLog) {
    Get-Content $tsfLog | Select-String -Pattern "GetTextExt|OnStartComposition|OnUpdateComposition|BindTextInput" | Select-Object -Last 10
}
