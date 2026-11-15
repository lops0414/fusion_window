param([string]$Tag = 'repro')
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
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$dump = "$root\artifacts\tmp\dump_$Tag.txt"
Remove-Item -LiteralPath $dump -Force -ErrorAction SilentlyContinue
$env:FUSION_GALLERY_PAGE = '0'
$env:FUSION_UI_TEST_DUMP = $dump
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$p = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
for ($i=0; $i -lt 100; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 1800
$hwnd = $p.MainWindowHandle
[E]::SetWindowPos($SetWindowPos($hwnd, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
Start-Sleep -Milliseconds 400
[E]::SetForegroundWindow($hwnd) | Out-Null
[UInt32]$kWmGalleryPage = 0x8000 + 0x70
[E]::SendMessageW($hwnd, $kWmGalleryPage, [IntPtr]13, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 900
$wr = New-Object E+RECT; [E]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
$cr = New-Object E+RECT; [E]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($hwnd, [ref]$o) | Out-Null
$cw = $cr.right; $ch = $cr.bottom
"  tag=$Tag client=${cw}x${ch} origin=$($o.x),$($o.y)"
function Shot([string]$name) {
  $out = "$root\artifacts\frames_bug\$Tag`_$name.png"
  $code = @"
import ctypes, ctypes.wintypes as wt
from PIL import Image
ctypes.windll.shcore.SetProcessDpiAwareness(2)
hwnd, w, h, path = $($hwnd.ToInt64()), $($wr.right-$wr.left), $($wr.bottom-$wr.top), r'$out'
hdc = ctypes.windll.user32.GetWindowDC(hwnd)
mdc = ctypes.windll.gdi32.CreateCompatibleDC(hdc)
bmp = ctypes.windll.gdi32.CreateCompatibleBitmap(hdc, w, h)
ctypes.windll.gdi32.SelectObject(mdc, bmp)
ctypes.windll.user32.PrintWindow(hwnd, mdc, 2)
class BMI(ctypes.Structure):
    _fields_ = [('biSize', wt.DWORD), ('biWidth', wt.LONG), ('biHeight', wt.LONG), ('biPlanes', wt.WORD), ('biBitCount', wt.WORD), ('biCompression', wt.DWORD), ('biSizeImage', wt.DWORD), ('biXPelsPerMeter', wt.LONG), ('biYPelsPerMeter', wt.LONG), ('biClrUsed', wt.DWORD), ('biClrImportant', wt.DWORD)]
b = BMI(); b.biSize = ctypes.sizeof(BMI); b.biWidth = w; b.biHeight = -h; b.biPlanes = 1; b.biBitCount = 32
buf = ctypes.create_string_buffer(w*h*4)
ctypes.windll.gdi32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(b), 0)
Image.frombuffer('RGBA', (w, h), buf, 'raw', 'BGRA', 0, 1).convert('RGB').save(path)
"@
  $tmp = "$env:TEMP\shot_$Tag`_$name.py"
  $code | Out-File -FilePath $tmp -Encoding utf8
  & 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $tmp
  "  shot $name -> $out"
}
function DumpLine { Get-Content -LiteralPath $dump -Tail 1 }
function F([string]$s, [string]$k) { $m = [regex]::Match($s, [regex]::Escape($k) + '=(""?)([^ "\r\n]*)'); if ($m.Success) { $m.Groups[2].Value } else { '?' } }
# 点进多行输入框
$x = $o.x + [int]($cw * (1450.0/2304.0)); $y = $o.y + [int]($ch * (600.0/1396.0))
[E]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 150
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 900
# 光标移到文末
[E]::keybd_event(0x11,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[E]::keybd_event(0x23,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[E]::keybd_event(0x23,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[E]::keybd_event(0x11,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400
Shot '01_initial'
$s = DumpLine
"  initial: win=" + (F $s 'win') + " layoutH=" + (F $s 'layoutH') + " viewH=" + (F $s 'viewH') + " scrollY=" + (F $s 'scrollY') + " showV=" + (F $s 'showV')
# 逐行敲 Enter（每行带一点字），制造"逐渐输入超出视图"
for ($i = 0; $i -lt 14; $i++) {
  [E]::keybd_event(0x0D,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
  [E]::keybd_event(0x0D,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
  Start-Sleep -Milliseconds 120
}
Start-Sleep -Milliseconds 800
Shot '02_typed_14_lines'
$s = DumpLine
"  typed : win=" + (F $s 'win') + " layoutH=" + (F $s 'layoutH') + " viewH=" + (F $s 'viewH') + " scrollY=" + (F $s 'scrollY') + " showV=" + (F $s 'showV') + " maxScrollY=" + (F $s 'maxScrollY')
"  typed caret=" + (F $s 'caret') + " anchor=" + (F $s 'anchor') + " text=" + (F $s 'text')
Start-Sleep -Milliseconds 200
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
