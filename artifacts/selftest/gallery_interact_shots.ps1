# R53/R54：交互/弹层证据截图（R6：DpiAware → 前台 → PrintWindow(h,hdc,2)）。
# 点击由应用侧内部合成（FUSION_GALLERY_CLICK_TRIGGER，R44：不移动/捕获真实指针，
# 走组件真实 OnPointerDown/OnPointerUp 命中链路），截图只做 PrintWindow。
param(
    [string]$Exe = "D:\contribute\fusion_window\build\Release\ui_gallery.exe",
    [string]$OutDir = "D:\contribute\fusion_window\artifacts\gallery\pages53"
)
[void][System.Reflection.Assembly]::LoadWithPartialName("System.Drawing")
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class GAL54 {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
[void][GAL54]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$key = "HKCU:\Software\FusionWindow\Gallery"
$env:FUSION_CAPTURE_FREEZE = "0"
$env:FUSION_GALLERY_LOG = ""

$shots = @(
    @{ Page = "color-picker";  Name = "page_color-picker";      Trigger = "" },
    @{ Page = "select";        Name = "page_select_open";       Trigger = "1" },
    @{ Page = "date-picker";   Name = "page_date-picker_open";  Trigger = "1" },
    @{ Page = "combobox";      Name = "page_combobox_open";     Trigger = "1" },
    @{ Page = "popover";       Name = "page_popover_open";      Trigger = "1" },
    @{ Page = "dialog";        Name = "page_dialog_open";       Trigger = "1" },
    @{ Page = "alert-dialog";  Name = "page_alert-dialog_open"; Trigger = "1" },
    @{ Page = "dropdown-menu"; Name = "page_dropdown-menu_open";Trigger = "1" },
    @{ Page = "context-menu";  Name = "page_context-menu_open"; Trigger = "1" },
    @{ Page = "command";       Name = "page_command_open";      Trigger = "1" },
    @{ Page = "button";        Name = "page_theme_menu_open";   Trigger = "theme" },
    @{ Page = "calendar";      Name = "page_calendar";          Trigger = "" },
    @{ Page = "menu-bar";      Name = "page_menu-bar";          Trigger = "" },
    @{ Page = "canvas";        Name = "page_canvas";            Trigger = "" }
)

foreach ($shot in $shots) {
    Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 300
    New-Item -Path $key -Force | Out-Null
    Set-ItemProperty -Path $key -Name "selectedPage" -Value $shot.Page
    Set-ItemProperty -Path $key -Name "expandedCategories" -Value "cat.basics;cat.selection;cat.text;cat.container;cat.list;cat.picker;cat.navigation;cat.media;cat.overlay"
    if ($shot.Trigger -ne "") { $env:FUSION_GALLERY_CLICK_TRIGGER = $shot.Trigger } else { Remove-Item Env:FUSION_GALLERY_CLICK_TRIGGER -ErrorAction SilentlyContinue }
    $p = Start-Process -FilePath $Exe -WorkingDirectory "D:\contribute\fusion_window" -PassThru
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 300; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
    if ($h -eq [IntPtr]::Zero) { Write-Output "NO_WINDOW page=$($shot.Page)"; continue }
    for ($i = 0; $i -lt 40; $i++) { [void][GAL54]::SetForegroundWindow($h); Start-Sleep -Milliseconds 120; if ([GAL54]::GetForegroundWindow() -eq $h) { break } }
    Start-Sleep -Milliseconds 2200
    $cl = New-Object GAL54+RECT; [void][GAL54]::GetClientRect($h, [ref]$cl)
    $w = $cl.Right - $cl.Left; $ht = $cl.Bottom - $cl.Top
    $bmp = [System.Drawing.Bitmap]::new($w, $ht)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc(); $ok = [GAL54]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
    $file = Join-Path $OutDir ($shot.Name + ".png")
    $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    Write-Output ("shot page={0} trigger={1} printWindow={2} client={3}x{4} path={5}" -f $shot.Page, $shot.Trigger, $ok, $w, $ht, $file)
    [void][GAL54]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { break } }
    if (-not $p.HasExited) { $p.Kill() }
}
Remove-Item Env:FUSION_GALLERY_CLICK_TRIGGER -ErrorAction SilentlyContinue
New-Item -Path $key -Force | Out-Null
Set-ItemProperty -Path $key -Name "selectedPage" -Value "button"
Set-ItemProperty -Path $key -Name "expandedCategories" -Value "cat.basics"