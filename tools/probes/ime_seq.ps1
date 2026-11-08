param([string]$Tag = 'demo')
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
$frames = "$root\artifacts\frames_ime"
New-Item -ItemType Directory -Force -Path $frames | Out-Null
$log = "$root\artifacts\tmp\ime_$Tag.txt"
$dump = "$root\artifacts\tmp\dump_ime_$Tag.txt"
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

function Key([int]$vk, [int]$scan) {
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
}
function Shot([string]$name) {
  $py = "$env:TEMP\shot_$name.py"
  @"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
ImageGrab.grab(all_screens=True).save(r'$frames\$Tag`_$name.png')
"@ | Out-File -FilePath $py -Encoding utf8
  & 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
  '  shot ' + $name
}
# 光标到文末 → 回车（新行）→ 连敲 N、I、H，每敲一个抓一帧
Key 0x23 0x4F    # End
Start-Sleep -Milliseconds 300
Shot '00_before_enter'
Key 0x0D 0x1C    # Enter
Start-Sleep -Milliseconds 600
Shot '01_after_enter'
Key 0x4E 0x31    # N
Start-Sleep -Milliseconds 900
Shot '02_key1_n'
Key 0x49 0x17    # I
Start-Sleep -Milliseconds 900
Shot '03_key2_i'
Key 0x48 0x23    # H
Start-Sleep -Milliseconds 900
Shot '04_key3_h'
Start-Sleep -Milliseconds 300
Stop-Process -Id $proc.Id -Force
Start-Sleep -Milliseconds 900
'  --- dump ---'
if (Test-Path $dump) { (Get-Content $dump -Tail 1) -replace '^', '  ' }
Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
Remove-Item Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
