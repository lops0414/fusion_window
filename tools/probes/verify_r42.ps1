Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W5 {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][W5]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$dir = "D:\contribute\fusion_window\artifacts\frames_ime"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
[void][W5]::SetForegroundWindow($h); Start-Sleep -Milliseconds 800
$r = New-Object W5+RECT
[void][W5]::GetWindowRect($h, [ref]$r)
$scale = ($r.Right - $r.Left) / 960.0
function Snap($name) {
  $w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap $w, $ht
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc(); [void][W5]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc)
  $bmp.Save((Join-Path $dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose()
}
# 点开"文件"
[void][W5]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](14*$scale))
Start-Sleep -Milliseconds 150
[W5]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 60
[W5]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 900
Snap "r42_a_folded.png"
# hover "打开近期" 父行
[void][W5]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](79*$scale))
Start-Sleep -Milliseconds 900
Snap "r42_b_hover.png"
# 斜向移入 flyout 内部（右侧约 x=400 逻辑, y=79）
for ($i=1; $i -le 8; $i++) {
  $t = $i / 8.0
  $x = $r.Left + [int]((240 + (400-240)*$t) * $scale)
  $y = $r.Top + [int](79 * $scale)
  [void][W5]::SetCursorPos($x, $y)
  Start-Sleep -Milliseconds 40
}
Start-Sleep -Milliseconds 400
Snap "r42_c_into_flyout.png"
[void][W5]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 500
if (!$p.HasExited) { $p.Kill() }
Write-Output ("scale=" + $scale + " saved r42_a_folded/r42_b_hover/r42_c_into_flyout")