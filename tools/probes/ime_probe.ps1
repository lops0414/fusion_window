$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$log = "$root\artifacts\tmp\probe.log"
$dump = "$root\artifacts\tmp\probe.dump"
Remove-Item -LiteralPath $log,$dump -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $log
$env:FUSION_UI_TEST_DUMP = $dump
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$proc = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2500
$h = $proc.MainWindowHandle
$wr = New-Object E+RECT; [E]::GetWindowRect($h, [ref]$wr) | Out-Null
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
"hwnd=$h windowRect=$($wr.left),$($wr.top)-$($wr.right),$($wr.bottom) client=$($cr.right)x$($cr.bottom) origin=$($o.x),$($o.y)"
$ok = [E]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 400
"SetForeground=$ok foreground=$([E]::GetForegroundWindow())"
$x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
"click at $x,$y"
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 200
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 800
"after click dump: " + $(if (Test-Path $dump) { (Get-Content $dump -Tail 1) } else { '<none>' })
[E]::keybd_event([byte]0x4E,0x31,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[E]::keybd_event([byte]0x4E,0x31,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 800
"after key n dump: " + $(if (Test-Path $dump) { (Get-Content $dump -Tail 1) } else { '<none>' })
"foreground now=$([E]::GetForegroundWindow())"
$py = 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe'
& $py -c "from PIL import ImageGrab; ImageGrab.grab(all_screens=True).save(r'D:\contribute\fusion_window\artifacts\tmp\probe.png')"
Stop-Process -Id $proc.Id -Force
Remove-Item Env:FUSION_TSF_LOG, Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue