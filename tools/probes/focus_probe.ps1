param([int]$Tabs = 0, [string]$Dump = 'D:\contribute\fusion_window\artifacts\tmp\ui_dump2.txt')
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class W2 {
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
Remove-Item -LiteralPath $Dump -Force -ErrorAction SilentlyContinue
$env:FUSION_GALLERY_PAGE = '13'
$env:FUSION_UI_TEST_DUMP = $Dump
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath 'D:\contribute\fusion_window\build\Release\ui_gallery.exe' -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 100; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 1500
[W2]::ShowWindow($hwnd, 9) | Out-Null
[W2]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 300
$rect = New-Object W2+RECT; [W2]::GetClientRect($hwnd, [ref]$rect) | Out-Null
$o = New-Object W2+POINT; [W2]::ClientToScreen($hwnd, [ref]$o) | Out-Null
"  lines at start: " + ((Get-Content -LiteralPath $Dump -ErrorAction SilentlyContinue | Measure-Object).Count)
# 点进多行输入框（box=370,248,1084,360 是组件坐标，取其中点）
$x = $o.x + 700; $y = $o.y + 300
[W2]::SetCursorPos($x, $y) | Out-Null
Start-Sleep -Milliseconds 150
[W2]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 80
[W2]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 900
"  after click lines: " + ((Get-Content -LiteralPath $Dump -ErrorAction SilentlyContinue | Measure-Object).Count)
Get-Content -LiteralPath $Dump -Tail 2 | ForEach-Object { '  | ' + $_ }
# Tab 若干次，看 focused 变化
for ($i = 1; $i -le $Tabs; $i++) {
  [W2]::SendMessageW($hwnd, 0x0100, [IntPtr]0x09, [IntPtr]1) | Out-Null  # WM_KEYDOWN VK_TAB
  Start-Sleep -Milliseconds 250
  $last = Get-Content -LiteralPath $Dump -Tail 1
  "  tab $i -> " + (($last -split ' ')[-4..-1] -join ' ')
}
Start-Sleep -Milliseconds 600
"  total lines: " + ((Get-Content -LiteralPath $Dump -ErrorAction SilentlyContinue | Measure-Object).Count)
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
