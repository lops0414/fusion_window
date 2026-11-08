$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class W3 {
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
Remove-Item -LiteralPath 'D:\contribute\fusion_window\artifacts\tmp\ui_dump3.txt' -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath 'D:\contribute\fusion_window\artifacts\tmp\gallery_log.txt' -Force -ErrorAction SilentlyContinue
$env:FUSION_GALLERY_PAGE = '13'
$env:FUSION_UI_TEST_DUMP = 'D:\contribute\fusion_window\artifacts\tmp\ui_dump3.txt'
$env:FUSION_GALLERY_LOG = 'D:\contribute\fusion_window\artifacts\tmp\gallery_log.txt'
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath 'D:\contribute\fusion_window\build\Release\ui_gallery.exe' -PassThru
for ($i = 0; $i -lt 100; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2000
$hwnd = $p.MainWindowHandle
$wr = New-Object W3+RECT; [W3]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
$cr = New-Object W3+RECT; [W3]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$o = New-Object W3+POINT; [W3]::ClientToScreen($hwnd, [ref]$o) | Out-Null
"  window rect=$($wr.left),$($wr.top),$($wr.right),$($wr.bottom)  client=$($cr.right)x$($cr.bottom) clientOrigin=$($o.x),$($o.y)"
"  foreground==hwnd: " + ([W3]::GetForegroundWindow() -eq $hwnd)
"  setforeground ok: " + [W3]::SetForegroundWindow($hwnd)
