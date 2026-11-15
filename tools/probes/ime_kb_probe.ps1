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
$log = "$root\artifacts\tmp\tsf_kb.txt"
$dump = "$root\artifacts\tmp\dump_kb.txt"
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
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 1200
# 用 keybd_event 敲 N（之前这样敲字母是能落进输入框的）
[E]::keybd_event(0x4E,0x31,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 90
[E]::keybd_event(0x4E,0x31,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 1200
$py = "$env:TEMP\fullshot2.py"
@"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
img = ImageGrab.grab(all_screens=True)
img.save(r'$root\artifacts\frames_ime\kb_after_n.png')
"@ | Out-File -FilePath $py -Encoding utf8
& 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
'  shot ok'
Start-Sleep -Milliseconds 300
Stop-Process -Id $proc.Id -Force
Start-Sleep -Milliseconds 900
'  --- 合成相关 trace ---'
(Select-String -LiteralPath $log -Pattern 'InsertTextAtSelection|SetText |SetSelection|GetText start|GetSelection' | Select-Object -Last 8 | ForEach-Object { '  ' + ($_.Line -replace '.*\] ', '') })
'  --- dump ---'
if (Test-Path $dump) { (Get-Content $dump -Tail 1) -replace '^', '  ' } else { '  (no dump)' }
Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
Remove-Item Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
