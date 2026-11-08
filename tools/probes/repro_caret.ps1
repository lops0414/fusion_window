param([string]$Page = '13', [int]$PasteChars = 4000, [int]$WheelNotches = 2, [string]$Dump = 'D:\contribute\fusion_window\artifacts\tmp\ui_dump.txt', [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe')
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class W {
  [DllImport("user32.dll", SetLastError=true)] public static extern IntPtr FindWindowW(string cls, string title);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
Remove-Item -LiteralPath $Dump -Force -ErrorAction SilentlyContinue
$txt = Get-Content -LiteralPath 'D:\contribute\fusion_window\artifacts\samples\候补圣女.txt' -Raw -Encoding UTF8
if ($txt.Length -gt $PasteChars) { $txt = $txt.Substring(0, $PasteChars) }
Set-Clipboard -Value $txt
Start-Sleep -Milliseconds 300
$env:FUSION_GALLERY_PAGE = $Page
$env:FUSION_UI_TEST_DUMP = $Dump
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 100; $i++) {
  Start-Sleep -Milliseconds 200
  $p.Refresh()
  if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { throw 'no window' }
Start-Sleep -Milliseconds 1500
[W]::ShowWindow($hwnd, 9) | Out-Null
[W]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 500
$rect = New-Object W+RECT
[W]::GetClientRect($hwnd, [ref]$rect) | Out-Null
$origin = New-Object W+POINT
[W]::ClientToScreen($hwnd, [ref]$origin) | Out-Null
$cw = $rect.right - $rect.left; $ch = $rect.bottom - $rect.top
"  client=${cw}x${ch} origin=$($origin.x),$($origin.y)"
function ClickClient([double]$fx, [double]$fy) {
  $x = $origin.x + [int]($cw * $fx); $y = $origin.y + [int]($ch * $fy)
  [W]::SetCursorPos($x, $y) | Out-Null
  Start-Sleep -Milliseconds 120
  [W]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 60
  [W]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
  "  click client=$([int]($cw*$fx)),$([int]($ch*$fy))"
}
# 多行输入框中心（按 2304x1396 画面的相对位置换算）
ClickClient (1450.0/2304.0) (600.0/1396.0)
Start-Sleep -Milliseconds 400
# Ctrl+V
[W]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 60
[W]::keybd_event(0x56, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 60
[W]::keybd_event(0x56, 0, 2, [UIntPtr]::Zero)
[W]::keybd_event(0x11, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 1200
"  pasted"
# 滚轮：光标停在输入框里
for ($i = 0; $i -lt $WheelNotches; $i++) {
  [W]::mouse_event(0x0800, 0, 0, -120, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 400
}
"  wheel done"
Start-Sleep -Milliseconds 1200
$p | Stop-Process -Force -ErrorAction SilentlyContinue
"  dump lines: " + ((Get-Content -LiteralPath $Dump -ErrorAction SilentlyContinue).Count)
