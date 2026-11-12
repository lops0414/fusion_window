# 11a: click transition button, capture trace + before/settled screenshots;
# click animate button for explicit-override comparison. Writes tr11a_<Label>.txt.
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$EvidenceDir,
    [Parameter(Mandatory = $true)][string]$MediaDir,
    [string]$Label = 'Release'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System; using System.Drawing; using System.Runtime.InteropServices;
public static class H11 {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, UIntPtr e);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    public static void Capture(IntPtr hwnd, string path) {
        RECT r = new RECT(); GetWindowRect(hwnd, ref r);
        int w = Math.Max(1, r.right - r.left), h = Math.Max(1, r.bottom - r.top);
        using (var bmp = new Bitmap(w, h)) {
            using (var g = Graphics.FromImage(bmp)) {
                IntPtr dc = g.GetHdc();
                PrintWindow(hwnd, dc, 2);
                g.ReleaseHdc(dc);
            }
            bmp.Save(path, System.Drawing.Imaging.ImageFormat.Png);
        }
    }
}
'@
[void][H11]::SetProcessDpiAwarenessContext([IntPtr](-4))
$trace = Join-Path $EvidenceDir "tr11a_click_$Label.trace.txt"
if (Test-Path -LiteralPath $trace) { Remove-Item -LiteralPath $trace -Force }
$env:FUSION_HELLO_TRACE = $trace
$proc = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 100
    $proc.Refresh()
    if ($proc.HasExited) { throw "ui_hello exited early" }
    if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break }
}
for ($i = 0; $i -lt 40; $i++) {
    [H11]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 50
    if ([H11]::GetForegroundWindow() -eq $hwnd) { break }
}
$layout = $null
for ($i = 0; $i -lt 60; $i++) {
    Start-Sleep -Milliseconds 50
    $layout = Select-String -LiteralPath $trace -Pattern '^layout ' | Select-Object -Last 1
    if ($layout) { break }
}
if (-not $layout) { throw 'no layout line' }
if ($layout.Line -notmatch 'transBtn=([-0-9.]+),([-0-9.]+),([-0-9.]+),([-0-9.]+) animBtn=([-0-9.]+),([-0-9.]+),([-0-9.]+),([-0-9.]+)') { throw "bad layout $($layout.Line)" }
$tx = ([double]$Matches[1] + [double]$Matches[3]) / 2.0
$ty = ([double]$Matches[2] + [double]$Matches[4]) / 2.0
$ax = ([double]$Matches[5] + [double]$Matches[7]) / 2.0
$ay = ([double]$Matches[6] + [double]$Matches[8]) / 2.0
$origin = New-Object H11+POINT
$origin.x = 0; $origin.y = 0
[H11]::ClientToScreen($hwnd, [ref]$origin) | Out-Null
$scale = [H11]::GetDpiForWindow($hwnd) / 96.0
if ($scale -le 0) { $scale = 1.0 }
Start-Sleep -Milliseconds 300
[H11]::Capture($hwnd, (Join-Path $MediaDir '11a_before.png'))

# transition button: press and hold a bit so the mid-transition screenshot can be taken.
$screenX = [int]($origin.x + $tx * $scale); $screenY = [int]($origin.y + $ty * $scale)
[H11]::SetCursorPos($screenX, $screenY) | Out-Null
Start-Sleep -Milliseconds 40
[H11]::mouse_event(0x2, 0, 0, 0, [UIntPtr]::Zero)
[H11]::mouse_event(0x4, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 55
[H11]::Capture($hwnd, (Join-Path $MediaDir '11a_mid.png'))
Start-Sleep -Milliseconds 400
[H11]::Capture($hwnd, (Join-Path $MediaDir '11a_after.png'))

# explicit animate button.
$screenX = [int]($origin.x + $ax * $scale); $screenY = [int]($origin.y + $ay * $scale)
[H11]::SetCursorPos($screenX, $screenY) | Out-Null
Start-Sleep -Milliseconds 40
[H11]::mouse_event(0x2, 0, 0, 0, [UIntPtr]::Zero)
[H11]::mouse_event(0x4, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 500
$sw = [Diagnostics.Stopwatch]::StartNew()
[H11]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $proc.WaitForExit(2000)
$sw.Stop()
if (-not $closed) { $proc.Kill(); $proc.WaitForExit() }
$proc.Refresh()
Select-String -LiteralPath $trace -Pattern '^h |^trans |^anim |^layout ' | ForEach-Object { $_.Line } | Set-Content -Encoding UTF8 (Join-Path $EvidenceDir "tr11a_$Label.txt")
$lines = @(Get-Content -LiteralPath $trace)
$transSettle = @($lines | Where-Object { $_ -match '^trans settle' })[-1]
$animSettle = @($lines | Where-Object { $_ -match '^anim settle' })[-1]
$transMid = @($lines | Where-Object { $_ -match '^h .* to=([0-9.]+) ' } | Where-Object { $_ -match ' to=([0-9.]+) ' -and [double]$Matches[1] -gt 0.36 -and [double]$Matches[1] -lt 0.99 }).Count
$animMid = @($lines | Where-Object { $_ -match '^h .* ao=([0-9.]+) ' } | Where-Object { $_ -match ' ao=([0-9.]+) ' -and [double]$Matches[1] -gt 0.36 -and [double]$Matches[1] -lt 0.99 }).Count
$transActive = @($lines | Where-Object { $_ -match '^h .* ta=1' }).Count
$animImplicitActive = @($lines | Where-Object { $_ -match '^h .* aa=1' }).Count
$summary = @"
11a ui_hello transition [$Label]
layout=$($layout.Line)
$transSettle
$animSettle
transition_intermediate_samples=$transMid
animate_intermediate_samples=$animMid
transition_Active_frames=$transActive
animate_transition_Active_frames=$animImplicitActive
closeMs=$($sw.ElapsedMilliseconds) exit=$($proc.ExitCode)
screenshots: 11a_before.png / 11a_mid.png / 11a_after.png
"@
$summary | Set-Content -Encoding UTF8 (Join-Path $EvidenceDir "tr11a_$Label.txt")
$summary
