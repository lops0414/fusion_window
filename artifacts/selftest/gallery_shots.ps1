# R53：53 控件画廊的分页截图（R6 口径：DpiAware → 前台 → PrintWindow(h,hdc,2)）。
# 不改窗口尺寸/位置；页面由注册表 selectedPage 指定（应用侧机制）。
param(
    [string]$Exe = "D:\contribute\fusion_window\build\Release\ui_gallery.exe",
    [string]$OutDir = "D:\contribute\fusion_window\artifacts\gallery\pages53",
    [string[]]$Pages = @("button", "color-picker", "select", "card", "tree-view", "date-picker", "tabs", "menu-bar", "command", "image-frame", "text-block", "canvas")
)
[void][System.Reflection.Assembly]::LoadWithPartialName("System.Drawing")
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class SHOT53 {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
[void][SHOT53]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$key = "HKCU:\Software\FusionWindow\Gallery"
foreach ($page in $Pages) {
    Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 300
    New-Item -Path $key -Force | Out-Null
    Set-ItemProperty -Path $key -Name "selectedPage" -Value $page
    Set-ItemProperty -Path $key -Name "expandedCategories" -Value "cat.basics;cat.selection;cat.container;cat.list;cat.picker;cat.navigation;cat.media;cat.overlay"
    $env:FUSION_CAPTURE_FREEZE = "1"
    $p = Start-Process -FilePath $Exe -WorkingDirectory "D:\contribute\fusion_window" -PassThru
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 300; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
    if ($h -eq [IntPtr]::Zero) { Write-Output "NO_WINDOW page=$page"; continue }
    for ($i = 0; $i -lt 40; $i++) { [void][SHOT53]::SetForegroundWindow($h); Start-Sleep -Milliseconds 120; if ([SHOT53]::GetForegroundWindow() -eq $h) { break } }
    Start-Sleep -Milliseconds 2200
    $cl = New-Object SHOT53+RECT; [void][SHOT53]::GetClientRect($h, [ref]$cl)
    $w = $cl.Right - $cl.Left; $ht = $cl.Bottom - $cl.Top
    $pt = New-Object SHOT53+POINT; [void][SHOT53]::ClientToScreen($h, [ref]$pt)
    $bmp = [System.Drawing.Bitmap]::new($w, $ht)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    $ok = [SHOT53]::PrintWindow($h, $hdc, 2)
    $g.ReleaseHdc($hdc); $g.Dispose()
    $file = Join-Path $OutDir ("page_" + ($page -replace '[^a-zA-Z0-9\-]', '_') + ".png")
    $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output ("shot page={0} printWindow={1} client={2}x{3} path={4}" -f $page, $ok, $w, $ht, $file)
    [void][SHOT53]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    for ($i = 0; $i -lt 50; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { break } }
    if (-not $p.HasExited) { $p.Kill() }
}
# 恢复默认选中（Button），避免影响后续 --idle 验收。
New-Item -Path $key -Force | Out-Null
Set-ItemProperty -Path $key -Name "selectedPage" -Value "button"
Set-ItemProperty -Path $key -Name "expandedCategories" -Value "cat.basics"