Add-Type @"
using System; using System.Runtime.InteropServices;
public class R15 {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
}
"@
[void][R15]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = $args[0]
if (-not $exe) { $exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe' }
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
for ($i=0; $i -lt 10; $i++) { [void][R15]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if ([R15]::GetForegroundWindow() -eq $h) { break } }
$dpi = [R15]::GetDpiForWindow($h); $s = $dpi / 96.0
'start zoomed=' + [R15]::IsZoomed($h)

function HitAt([double]$offDip) {
  $r = New-Object R15+RECT; [void][R15]::GetWindowRect($h, [ref]$r)
  $x = $r.right - [int]($offDip * $s); $y = $r.top + [int](14 * $s)
  $lp = [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
  return [R15]::SendMessage($h, 0x0084, [IntPtr]::Zero, $lp).ToInt64()
}
function ClickAt([double]$offDip) {
  $r = New-Object R15+RECT; [void][R15]::GetWindowRect($h, [ref]$r)
  $x = $r.right - [int]($offDip * $s); $y = $r.top + [int](14 * $s)
  [void][R15]::SetCursorPos($x, $y); Start-Sleep -Milliseconds 200
  [R15]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 80
  [R15]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 700
}

for ($n=1; $n -le 6; $n++) {
  $codes = @()
  foreach ($off in 26,60,106) { $codes += (HitAt $off) }
  "iter$n hit(close,max,min)=" + ($codes -join ',') + ' zoomed=' + [R15]::IsZoomed($h)
  ClickAt 60
  "iter$n after max click zoomed=" + [R15]::IsZoomed($h)
}
$codes = @(); foreach ($off in 26,60,106) { $codes += (HitAt $off) }
'final hit(close,max,min)=' + ($codes -join ',')
ClickAt 26
for ($i=0; $i -lt 8; $i++) { Start-Sleep -Milliseconds 250; $p.Refresh(); if ($p.HasExited) { break } }
'close exited=' + $p.HasExited
if (!$p.HasExited) { [void][R15]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 800 }
$p.Refresh(); 'after wm_close exited=' + $p.HasExited
if (!$p.HasExited) { $p.Kill() }