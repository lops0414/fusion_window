$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
  [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
  [StructLayout(LayoutKind.Explicit)] public struct INPUT { [FieldOffset(0)] public uint type; [FieldOffset(8)] public KEYBDINPUT ki; }
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern uint SendInput(uint n, INPUT[] inputs, int size);
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$log = "$root\artifacts\tmp\tsf_type.txt"
Remove-Item -LiteralPath $log -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $log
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
# End 键：把光标带到文本末尾（demo 已有 44 字）
function SendVk([int]$vk, [int]$scan) {
  $down = New-Object E+INPUT; $down.type = 1; $down.ki.wVk = [uint16]$vk; $down.ki.wScan = [uint16]$scan; $down.ki.dwFlags = 0
  $up   = New-Object E+INPUT; $up.type = 1;   $up.ki.wVk = [uint16]$vk; $up.ki.wScan = [uint16]$scan; $up.ki.dwFlags = 2
  [E]::SendInput(1, @($down), [System.Runtime.InteropServices.Marshal]::SizeOf([type][E+INPUT])) | Out-Null
  Start-Sleep -Milliseconds 40
  [E]::SendInput(1, @($up), [System.Runtime.InteropServices.Marshal]::SizeOf([type][E+INPUT])) | Out-Null
  Start-Sleep -Milliseconds 120
}
SendVk 0x23 0x4F   # End
Start-Sleep -Milliseconds 400
SendVk 0x0D 0x1C   # Enter
Start-Sleep -Milliseconds 700
SendVk 0x4E 0x31   # N
Start-Sleep -Milliseconds 900
# 全屏截图（候选窗是独立窗口，必须全屏抓）
$py = "$env:TEMP\fullshot.py"
@"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
ImageGrab.grab(all_screens=True).save(r'$root\artifacts\frames_ime\probe_after_n.png')
"@ | Out-File -FilePath $py -Encoding utf8
New-Item -ItemType Directory -Force -Path "$root\artifacts\frames_ime" | Out-Null
& 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
'  shot taken'
Start-Sleep -Milliseconds 300
Stop-Process -Id $proc.Id -Force
Start-Sleep -Milliseconds 900
'  --- 有写锁/写操作吗 ---'
Select-String -LiteralPath $log -Pattern 'InsertTextAtSelection|SetText |SetSelection|StartComposition|GetText start' | Select-Object -Last 12 | ForEach-Object { '  ' + ($_.Line -replace '.*\] ', '') }
Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
