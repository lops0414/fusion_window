Add-Type @"
using System; using System.Runtime.InteropServices;
public class R14B {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
}
"@
[void][R14B]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe'

$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
for ($i=0; $i -lt 10; $i++) { [void][R14B]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if ([R14B]::GetForegroundWindow() -eq $h) { break } }
$r = New-Object R14B+RECT; [void][R14B]::GetWindowRect($h, [ref]$r)
$dpi = [R14B]::GetDpiForWindow($h); $s = $dpi / 96.0
$y = $r.top + [int](14 * $s)
$closeX = $null
foreach ($off in 16,20,26,32,40,60) {
  $x = $r.right - [int]($off * $s)
  $lp = [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
  $hit = [R14B]::SendMessage($h, 0x0084, [IntPtr]::Zero, $lp).ToInt64()
  "offset=$off dip -> hit=$hit"
  if ($hit -eq 20 -and $null -eq $closeX) { $closeX = $x }
}
if ($null -ne $closeX) {
  $lp = [IntPtr](($y -shl 16) -bor ($closeX -band 0xFFFF))
  [void][R14B]::PostMessage($h, 0x00A1, [IntPtr]20, $lp)
  Start-Sleep -Milliseconds 80
  [void][R14B]::PostMessage($h, 0x00A2, [IntPtr]20, $lp)
  Start-Sleep -Milliseconds 900
  $p.Refresh()
  'close_click_at_x=' + $closeX + ' exited=' + $p.HasExited
} else { 'HTCLOSE not found in scan' }
if (!$p.HasExited) { [void][R14B]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 600 }
if (!$p.HasExited) { $p.Kill() }