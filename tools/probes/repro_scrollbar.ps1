param([string]$Tag = 'after')
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);

  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$env:FUSION_GALLERY_PAGE = '0'
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 600

function StartApp([string]$dumpName) {
  $dump = "$root\artifacts\tmp\$dumpName"
  Remove-Item -LiteralPath $dump -Force -ErrorAction SilentlyContinue
  $env:FUSION_UI_TEST_DUMP = $dump
  $proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
  for ($i=0; $i -lt 100; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
  Start-Sleep -Milliseconds 1800
  $h = $proc.MainWindowHandle
  [E]::SetWindowPos($SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
  Start-Sleep -Milliseconds 400
  [E]::SetForegroundWindow($h) | Out-Null
  [E]::SendMessageW($h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 900
  $wr = New-Object E+RECT; [E]::GetWindowRect($h, [ref]$wr) | Out-Null
  $cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
  $o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
  return [pscustomobject]@{ Proc = $proc; Hwnd = $h; ClientW = $cr.right; ClientH = $cr.bottom; OriginX = $o.x; OriginY = $o.y; Dump = $dump; WinW = $wr.right-$wr.left; WinH = $wr.bottom-$wr.top }
}

function Shot($app, [string]$name) {
  # 用屏幕抓取（DWM 合成结果）而不是 PrintWindow：DComp 换链窗口的
  # PrintWindow 会拿到重定向表面，实测比当前帧晚十几帧，截图会"穿越"。
  $out = "$root\artifacts\frames_scrollbar\$Tag`_$name.png"
  New-Item -ItemType Directory -Force -Path "$root\artifacts\frames_scrollbar" | Out-Null
  $code = @"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
ImageGrab.grab(bbox=($($app.OriginX - 13), $($app.OriginY - 58), $($app.OriginX - 13 + $($app.WinW)), $($app.OriginY - 58 + $($app.WinH))), all_screens=True).save(r'$out')
"@
  $tmp = "$env:TEMP\shotgrab_$Tag`_$name.py"
  $code | Out-File -FilePath $tmp -Encoding utf8
  & 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $tmp
  "  shot -> $out"
}
function SetClip([string]$text) {
  for ($k = 0; $k -lt 20; $k++) {
    try { Set-Clipboard -Value $text; return } catch { Start-Sleep -Milliseconds 120 }
  }
  throw 'clipboard busy'
}

function ClickInput($app) {
  $x = $app.OriginX + [int]($app.ClientW * (1450.0/2304.0))
  $y = $app.OriginY + [int]($app.ClientH * (600.0/1396.0))
  [E]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 150
  [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
  [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 900
}
function CtrlEnd {
  [E]::keybd_event(0x11,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [E]::keybd_event(0x23,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [E]::keybd_event(0x23,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [E]::keybd_event(0x11,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 300
}
function StopApp($app) {
  Stop-Process -Id $app.Proc.Id -Force
  Start-Sleep -Milliseconds 700     # 等 ofstream 析构刷盘
  if (Test-Path $app.Dump) { (Get-Content -LiteralPath $app.Dump -Tail 1) } else { '' }
}

# ---------- 场景 A：逐行输入 14 行 ----------
$app = StartApp "dump_typed_$Tag.txt"
"  A client=$($app.ClientW)x$($app.ClientH) origin=$($app.OriginX),$($app.OriginY)"
ClickInput $app
CtrlEnd
Shot $app 'A1_typed_before'
# 逐行喂新行：每行一次 Ctrl+V（真实输入事件，走同一条 InsertText 路径）。
# 不用 keybd_event 敲字母+回车：中英混输时 Enter 会被输入法当合成提交吃掉；
# 也不用 PostMessage(WM_CHAR)：消息洪泛下窗口画面会落后十几帧，截图不可信。
for ($i = 0; $i -lt 14; $i++) {
  SetClip ("LINE {0}`r`n" -f $i)
  [E]::keybd_event(0x11,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
  [E]::keybd_event(0x56,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
  [E]::keybd_event(0x56,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
  [E]::keybd_event(0x11,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 180
}

Shot $app 'A2_typed_14_lines'
# 滚轮在"逐行输入溢出"时也必须生效（老实现 showVerticalScroll=0 会直接 return false）
$wheelNotches = 0
if (-not $env:NO_WHEEL) { $wheelNotches = 2 }
for ($k = 0; $k -lt $wheelNotches; $k++) {
  [E]::mouse_event(0x0800,0,0,120,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400
}
Start-Sleep -Milliseconds 400
Shot $app 'A3_typed_wheel_up'
$line = StopApp $app
"  typed: $line"

# ---------- 场景 B：粘贴 6000 字 ----------
$app = StartApp "dump_paste_$Tag.txt"
$txt = [System.IO.File]::ReadAllText("$root\artifacts\samples\候补圣女.txt")
Set-Clipboard -Value $txt.Substring(0, 6000)
ClickInput $app
[E]::keybd_event(0x11,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 70
[E]::keybd_event(0x56,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 70
[E]::keybd_event(0x56,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 70
[E]::keybd_event(0x11,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 2000
Shot $app 'B1_paste_6000'
$line = StopApp $app
"  paste: $line"
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
