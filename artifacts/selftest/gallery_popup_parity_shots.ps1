# R47/R55: capture Select / Popover in same-size window, same theme (light).
# R6: DpiAware -> foreground -> PrintWindow(h,hdc,2); never resize/move the window.
param(
    [string]$Exe = "D:\contribute\fusion_window\build\Release\ui_gallery.exe",
    [string]$OutDir = "D:\contribute\fusion_window\artifacts\gallery"
)
[void][System.Reflection.Assembly]::LoadWithPartialName("System.Drawing")
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class GALPAR {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][GALPAR]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$key = "HKCU:\Software\FusionWindow\Gallery"
$env:FUSION_CAPTURE_FREEZE = "0"
$env:FUSION_GALLERY_LOG = ""
Remove-Item Env:FUSION_GALLERY_THEME -ErrorAction SilentlyContinue

$shots = @(
    @{ Page = "select";  Name = "select_open" },
    @{ Page = "popover"; Name = "popover_open" }
)

foreach ($shot in $shots) {
    Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 300
    New-Item -Path $key -Force | Out-Null
    Set-ItemProperty -Path $key -Name "selectedPage" -Value $shot.Page
    Set-ItemProperty -Path $key -Name "expandedCategories" -Value "cat.basics;cat.selection;cat.text;cat.container;cat.list;cat.picker;cat.navigation;cat.media;cat.overlay"
    $env:FUSION_GALLERY_CLICK_TRIGGER = "1"
    $p = Start-Process -FilePath $Exe -WorkingDirectory "D:\contribute\fusion_window" -PassThru
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 300; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
    if ($h -eq [IntPtr]::Zero) { Write-Output "NO_WINDOW page=$($shot.Page)"; continue }
    for ($i = 0; $i -lt 40; $i++) { [void][GALPAR]::SetForegroundWindow($h); Start-Sleep -Milliseconds 120; if ([GALPAR]::GetForegroundWindow() -eq $h) { break } }
    Start-Sleep -Milliseconds 2200
    $cl = New-Object GALPAR+RECT; [void][GALPAR]::GetClientRect($h, [ref]$cl)
    $w = $cl.Right - $cl.Left; $ht = $cl.Bottom - $cl.Top
    $bmp = [System.Drawing.Bitmap]::new($w, $ht)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc(); $ok = [GALPAR]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
    $file = Join-Path $OutDir ($shot.Name + ".png")
    $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    Write-Output ("shot page={0} theme=light printWindow={1} client={2}x{3} path={4}" -f $shot.Page, $ok, $w, $ht, $file)
    [void][GALPAR]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { break } }
    if (-not $p.HasExited) { $p.Kill() }
}
Remove-Item Env:FUSION_GALLERY_CLICK_TRIGGER -ErrorAction SilentlyContinue
New-Item -Path $key -Force | Out-Null
Set-ItemProperty -Path $key -Name "selectedPage" -Value "button"
Set-ItemProperty -Path $key -Name "expandedCategories" -Value "cat.basics"