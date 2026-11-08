Add-Type @"
using System; using System.Runtime.InteropServices;
public class R14D {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
}
"@
[void][R14D]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe'
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
for ($i=0; $i -lt 10; $i++) { [void][R14D]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if ([R14D]::GetForegroundWindow() -eq $h) { break } }
$r = New-Object R14D+RECT; [void][R14D]::GetWindowRect($h, [ref]$r)
$dpi = [R14D]::GetDpiForWindow($h); $s = $dpi / 96.0
$x = $r.right - [int](26 * $s); $y = $r.top + [int](14 * $s)
$lp = [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
'hittest at close = ' + [R14D]::SendMessage($h, 0x0084, [IntPtr]::Zero, $lp).ToInt64()
[void][R14D]::SetCursorPos($x, $y); Start-Sleep -Milliseconds 200
[R14D]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 80
[R14D]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
for ($i=0; $i -lt 12; $i++) { Start-Sleep -Milliseconds 250; $p.Refresh(); if ($p.HasExited) { break } }
'close exited=' + $p.HasExited
if (!$p.HasExited) { [void][R14D]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 800 }
$p.Refresh(); 'after wm_close exited=' + $p.HasExited
if (!$p.HasExited) { $p.Kill() }