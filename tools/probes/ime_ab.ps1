$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$log = "$root\artifacts\tmp\ime_trace3.txt"
$dump = "$root\artifacts\tmp\dump_trace3.txt"
Remove-Item -LiteralPath $log,$dump -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $log
$env:FUSION_UI_TEST_DUMP = $dump
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$proc = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2500
$h = $proc.MainWindowHandle
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
[E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 200
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 900
function Key([int]$vk,[int]$scan){ [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60; [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80 }
'  === 场景A：不按回车，直接敲 N ==='
$markA = (Get-Content $log -ErrorAction SilentlyContinue).Count
Key 0x4E 0x31
Start-Sleep -Milliseconds 1200
$A = Get-Content $log | Select-Object -Skip $markA
'  --- 场景A trace ---'
$A | ForEach-Object { ($_ -replace '^.*\] ', '') } | ForEach-Object { '  ' + $_ }
Key 0x1B 0x01   # Esc 取消合成
Start-Sleep -Milliseconds 500
'  --- dump A ---'
(Get-Content $dump -Tail 1) -replace '^', '  '
'  === 场景B：End + 回车 + 敲 N ==='
$markB = (Get-Content $log).Count
Key 0x23 0x4F
Start-Sleep -Milliseconds 300
Key 0x0D 0x1C
Start-Sleep -Milliseconds 500
Key 0x4E 0x31
Start-Sleep -Milliseconds 1200
$B = Get-Content $log | Select-Object -Skip $markB
'  --- 场景B trace ---'
$B | ForEach-Object { ($_ -replace '^.*\] ', '') } | ForEach-Object { '  ' + $_ }
'  --- dump B ---'
(Get-Content $dump -Tail 1) -replace '^', '  '
Stop-Process -Id $proc.Id -Force
Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
Remove-Item Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
