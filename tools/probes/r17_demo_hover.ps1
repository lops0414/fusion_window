Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public class R17 {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
}
"@
[void][R17]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe'
$dir = 'D:\contribute\fusion_window\artifacts\r17'
New-Item -ItemType Directory -Force $dir | Out-Null
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2800
$h = $p.MainWindowHandle
for ($i=0; $i -lt 10; $i++) { [void][R17]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if ([R17]::GetForegroundWindow() -eq $h) { break } }
$r = New-Object R17+RECT; [void][R17]::GetWindowRect($h, [ref]$r)
$dpi = [R17]::GetDpiForWindow($h); $s = $dpi / 96.0
$w = $r.right - $r.left; $ht = $r.bottom - $r.top

function Shot([string]$name) {
  $b = New-Object System.Drawing.Bitmap $w, $ht
  $g = [System.Drawing.Graphics]::FromImage($b); $hd = $g.GetHdc()
  [void][R17]::PrintWindow($h, $hd, 2); $g.ReleaseHdc($hd)
  $b.Save((Join-Path $dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $b.Dispose()
}

# 光标移到窗口中间（不 hover 三键）
[void][R17]::SetCursorPos($r.left + [int]($w/2), $r.top + [int]($ht/2))
Start-Sleep -Milliseconds 600
Shot 'away.png'
# 光标 hover 关闭键
$cx = $r.right - [int](26*$s); $cy = $r.top + [int](14*$s)
[void][R17]::SetCursorPos($cx, $cy)
Start-Sleep -Milliseconds 700
Shot 'hover_close.png'
# 真实点击
[R17]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 80
[R17]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
for ($i=0; $i -lt 10; $i++) { Start-Sleep -Milliseconds 250; $p.Refresh(); if ($p.HasExited) { break } }
'hover_close_then_click exited=' + $p.HasExited
if (!$p.HasExited) { [void][R17]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 800 }
if (!$p.HasExited) { $p.Kill() }
'shots in ' + $dir