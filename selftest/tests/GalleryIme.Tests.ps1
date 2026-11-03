$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

Add-Type -ReferencedAssemblies "System.Drawing.dll" -TypeDefinition @"
using System;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Threading.Tasks;

public struct GPOINT { public int X; public int Y; }
public struct GRECT { public int Left; public int Top; public int Right; public int Bottom; }

public static class GNative {
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll", SetLastError = true)] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool GetClientRect(IntPtr hWnd, out GRECT rect);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool ClientToScreen(IntPtr hWnd, ref GPOINT point);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll", SetLastError = true)] public static extern void mouse_event(uint dwFlags, uint dx, uint dy, uint dwData, UIntPtr dwExtraInfo);
    [DllImport("user32.dll", SetLastError = true)] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdcBlt, uint nFlags);
}

public static class GSaver {
    public static void SaveAndWait(Bitmap bmp, string path) {
        try { bmp.Save(path, ImageFormat.Png); } catch { } finally { bmp.Dispose(); }
    }
}
"@

[void][GNative]::SetProcessDPIAware()

$root = Split-Path -Parent $ArtifactsDir
$exe = Join-Path $root "build\Debug\ui_gallery.exe"
$outDir = Join-Path $ArtifactsDir "pic\gallery_ime"
if (-not (Test-Path $outDir)) { New-Item -ItemType Directory -Force -Path $outDir | Out-Null }
$logDir = Join-Path $root "artifacts\log"
$logPath = Join-Path $logDir "tsf.log"

if (-not (Test-Path $exe)) { throw "找不到 $exe" }
foreach ($d in @($outDir, $logDir)) {
    if (-not (Test-Path $d)) { New-Item -ItemType Directory -Path $d -Force | Out-Null }
}
if (Test-Path $logPath) { Remove-Item $logPath -Force }

# TSF 输入法必须按 profile 激活；只有 [Ime]::ActivatePinyin() 能真正拉起微软拼音。
$imeActive = $false
if (-not $SkipIme) {
    $cs = Join-Path $ArtifactsDir "ime_helper.cs"
    if (Test-Path $cs) {
        if (-not ("Ime" -as [type])) { Add-Type -Path $cs }
        try {
            $hr = [Ime]::ActivatePinyin()
            $imeActive = ($hr -ge 0)
            Write-Host ("ActivatePinyin hr=0x{0:X8} active={1}" -f $hr, $imeActive)
        } catch {
            Write-Host ("ActivatePinyin 失败: {0}" -f $_.Exception.Message)
        }
        Start-Sleep -Milliseconds 450
    } else {
        Write-Host "找不到 ime_helper.cs，跳过输入法激活"
    }
}

$env:FUSION_TSF_LOG = $logPath
$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$proc.Refresh()
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq [IntPtr]::Zero) { throw "拿不到窗口句柄" }

[void][GNative]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 700

$origin = New-Object GPOINT
[void][GNative]::ClientToScreen($hwnd, [ref]$origin)
$rect = New-Object GRECT
[void][GNative]::GetClientRect($hwnd, [ref]$rect)

# 设计稿 1148 宽，用客户区实际宽度反推缩放比，不硬编码 DPI。
$scale = [math]::Round($rect.Right / 1148.0, 2)
$clickX = $origin.X + [int](165 * $scale)
$clickY = $origin.Y + [int](154 * $scale)
Write-Host ("client={0}x{1} scale={2} click=({3},{4})" -f $rect.Right, $rect.Bottom, $scale, $clickX, $clickY)

[void][GNative]::SetCursorPos($clickX, $clickY)
Start-Sleep -Milliseconds 300
[GNative]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
[GNative]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 900

if (-not $NoKeys) {
    foreach ($ch in $Keys.ToCharArray()) {
        $vk = [byte][char]::ToUpperInvariant($ch)
        [GNative]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 90
        [GNative]::keybd_event($vk, 0, 2, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 190
    }
    Start-Sleep -Milliseconds 1000

    # 再按一次空格选第一个候选：能上屏汉字说明组合真的成立并提交成功，
    # 只留下拼音字母则说明输入法根本没进入组合。
    [GNative]::keybd_event(0x20, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 130
    [GNative]::keybd_event(0x20, 0, 2, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 800
} else {
    # 不按键：只保留焦点，用来观察 placeholder 与 caret 是否对齐。
    Start-Sleep -Milliseconds 600
}

# 候选框是独立的系统窗口，PrintWindow 只截应用客户区，截不到它。
# FullScreen 走 CopyFromScreen 抓整个屏幕，候选框才可见。
if ($FullScreen) {
    $vs = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $bitmap = New-Object System.Drawing.Bitmap $vs.Width, $vs.Height
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $graphics.CopyFromScreen($vs.X, $vs.Y, 0, 0, $bitmap.Size, [System.Drawing.CopyPixelOperation]::SourceCopy)
    $graphics.Dispose()
} else {
    $bitmap = New-Object System.Drawing.Bitmap $rect.Right, $rect.Bottom
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $hdc = $graphics.GetHdc()
    [void][GNative]::PrintWindow($hwnd, $hdc, 2)
    $graphics.ReleaseHdc($hdc)
    $graphics.Dispose()
}
$shotPath = Join-Path $outDir $Shot
[GSaver]::SaveAndWait($bitmap, $shotPath)

Stop-Process -Id $proc.Id -Force
Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 350

Write-Host ("shot={0} exists={1}" -f $shotPath, (Test-Path $shotPath))
if (Test-Path $logPath) {
    Write-Host "--- tsf.log ---"
    Get-Content $logPath | Select-Object -First 40 | ForEach-Object { Write-Host $_ }
} else {
    Write-Host "tsf.log 未生成"
}