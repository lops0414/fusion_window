Add-Type @"
using System; using System.Runtime.InteropServices;
public class R16 {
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
[void][R16]::SetProcessDpiAwarenessContext([IntPtr](-4))
$root = 'D:\contribute\fusion_window\build\Release'
$exes = 'fusion_window','ui_hello','ui_gallery','ui_menu_test','ui_app_scene','ui_layout_repro','ui_seg_repro','ui_widgets_smoke','ui_step8_test'
$results = @()
foreach ($name in $exes) {
  $exe = Join-Path $root ($name + '.exe')
  if (-not (Test-Path $exe)) { $results += "$name MISSING"; continue }
  $p = Start-Process -FilePath $exe -PassThru
  Start-Sleep -Milliseconds 2800
  $h = $p.MainWindowHandle
  if ($h -eq [IntPtr]::Zero) { $results += "$name NO-WINDOW"; if(!$p.HasExited){$p.Kill()}; continue }
  for ($i=0; $i -lt 8; $i++) { [void][R16]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if ([R16]::GetForegroundWindow() -eq $h) { break } }
  $dpi = [R16]::GetDpiForWindow($h); $s = $dpi / 96.0
  $r = New-Object R16+RECT; [void][R16]::GetWindowRect($h, [ref]$r)
  $x = $r.right - [int](26 * $s); $y = $r.top + [int](14 * $s)
  $lp = [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
  $hit = [R16]::SendMessage($h, 0x0084, [IntPtr]::Zero, $lp).ToInt64()
  [void][R16]::SetCursorPos($x, $y); Start-Sleep -Milliseconds 200
  [R16]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 80
  [R16]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
  for ($i=0; $i -lt 12; $i++) { Start-Sleep -Milliseconds 250; $p.Refresh(); if ($p.HasExited) { break } }
  $results += ("{0}: hit={1} close_exit={2}" -f $name, $hit, $p.HasExited)
  if (!$p.HasExited) { [void][R16]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 800; $p.Refresh() }
  if (!$p.HasExited) { $p.Kill() }
}
$results | ForEach-Object { $_ }