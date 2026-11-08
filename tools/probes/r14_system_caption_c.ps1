Add-Type @"
using System; using System.Runtime.InteropServices;
public class R14C {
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
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
}
"@
[void][R14C]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe'
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
for ($i=0; $i -lt 10; $i++) { [void][R14C]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if ([R14C]::GetForegroundWindow() -eq $h) { break } }
$r = New-Object R14C+RECT; [void][R14C]::GetWindowRect($h, [ref]$r)
$dpi = [R14C]::GetDpiForWindow($h); $s = $dpi / 96.0
$y = $r.top + [int](14 * $s)

function ClickAt([int]$x, [int]$cy) {
  [void][R14C]::SetCursorPos($x, $cy); Start-Sleep -Milliseconds 150
  [R14C]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 60
  [R14C]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 700
}

# 1) 最大化按钮（offset 60 dip）：点两次应 toggle
$maxX = $r.right - [int](60 * $s)
'before zoomed=' + [R14C]::IsZoomed($h)
ClickAt $maxX $y
'after click#1 zoomed=' + [R14C]::IsZoomed($h)
$r2 = New-Object R14C+RECT; [void][R14C]::GetWindowRect($h, [ref]$r2)
$maxX2 = $r2.right - [int](60 * $s)
ClickAt $maxX2 ($r2.top + [int](14 * $s))
'after click#2 zoomed=' + [R14C]::IsZoomed($h)

# 2) 关闭按钮（offset 26 dip）
$r3 = New-Object R14C+RECT; [void][R14C]::GetWindowRect($h, [ref]$r3)
$closeX = $r3.right - [int](26 * $s)
ClickAt $closeX ($r3.top + [int](14 * $s))
Start-Sleep -Milliseconds 500
$p.Refresh()
'close_click exited=' + $p.HasExited
if (!$p.HasExited) { [void][R14C]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 600 }
if (!$p.HasExited) { $p.Kill() }