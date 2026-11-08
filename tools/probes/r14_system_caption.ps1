Add-Type @"
using System; using System.Runtime.InteropServices;
public class R14 {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
}
"@
[void][R14]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe'

function Probe([string]$label) {
  $p = Start-Process -FilePath $exe -PassThru
  Start-Sleep -Milliseconds 2600
  $h = $p.MainWindowHandle
  if ($h -eq [IntPtr]::Zero) { "${label}: no-window"; return }
  for ($i=0; $i -lt 10; $i++) { [void][R14]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if ([R14]::GetForegroundWindow() -eq $h) { break } }
  $r = New-Object R14+RECT; [void][R14]::GetWindowRect($h, [ref]$r)
  $dpi = [R14]::GetDpiForWindow($h); $s = $dpi / 96.0
  $y = $r.top + [int](14 * $s)
  $codes = @()
  foreach ($off in 30,80,130,180,230) {
    $lp = [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
    $hit = [R14]::SendMessage($h, 0x0084, [IntPtr]::Zero, $lp).ToInt64()
    $codes += ("x=-{0}dip:{1}" -f (10 + $k*50), $hit)
  }
  "$label dpi=$dpi hwnd=$h " + ($codes -join '  ')
  # 鐐瑰叧闂細WM_NCLBUTTONDOWN/UP + HTCLOSE锛堟ā鎷熺湡瀹炵偣鍑昏矾寰勶級
  $cx = $r.right - [int](30 * $s); $cy = $y
  $lp = [IntPtr](($cy -shl 16) -bor ($cx -band 0xFFFF))
  [void][R14]::PostMessage($h, 0x00A1, [IntPtr]20, $lp)   # WM_NCLBUTTONDOWN HTCLOSE
  [void][R14]::PostMessage($h, 0x00A2, [IntPtr]20, $lp)   # WM_NCLBUTTONUP
  Start-Sleep -Milliseconds 900
  $p.Refresh()
  "$label close-click exited=" + $p.HasExited
  if (!$p.HasExited) { [void][R14]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 600 }
  if (!$p.HasExited) { $p.Kill() }
}

Probe 'demo-System'
Probe 'demo-System-2'

