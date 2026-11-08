Add-Type @"
using System; using System.Runtime.InteropServices;
public class R14E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
}
"@
[void][R14E]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe'
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
for ($i=0; $i -lt 10; $i++) { [void][R14E]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if ([R14E]::GetForegroundWindow() -eq $h) { break } }
$dpi = [R14E]::GetDpiForWindow($h); $s = $dpi / 96.0

function ClickDip([string]$edge, [double]$offDip, [double]$yDip) {
  $r = New-Object R14E+RECT; [void][R14E]::GetWindowRect($h, [ref]$r)
  $x = $r.right - [int]($offDip * $s); $y = $r.top + [int]($yDip * $s)
  [void][R14E]::SetCursorPos($x, $y); Start-Sleep -Milliseconds 200
  [R14E]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 80
  [R14E]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 800
}

'initial zoomed=' + [R14E]::IsZoomed($h)
ClickDip right 60 14
'max click#1 zoomed=' + [R14E]::IsZoomed($h)
ClickDip right 60 14
'max click#2 zoomed=' + [R14E]::IsZoomed($h)
ClickDip right 106 14
'min click iconic=' + [R14E]::IsIconic($h)
if (!$p.HasExited) { [void][R14E]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 800 }
if (!$p.HasExited) { $p.Kill() }