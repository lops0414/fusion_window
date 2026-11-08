$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Runtime.InteropServices;
using System.Drawing;
public class FT {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool t);
  [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
public class FontProbe {
  // Returns changed-pixel count and writes a red-on-gray diff image.
  public static int[] Diff(Bitmap a, Bitmap b, string outPath) {
    int w = Math.Min(a.Width, b.Width), h = Math.Min(a.Height, b.Height);
    int count = 0;
    using (Bitmap d = new Bitmap(w, h))
    using (Graphics g = Graphics.FromImage(d)) {
      g.Clear(Color.FromArgb(255, 245, 245, 245));
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          Color p = a.GetPixel(x, y), q = b.GetPixel(x, y);
          if (p.ToArgb() != q.ToArgb()) { d.SetPixel(x, y, Color.Red); ++count; }
        }
      }
      d.Save(outPath, System.Drawing.Imaging.ImageFormat.Png);
    }
    return new int[] { count, w, h };
  }
}
"@

[void][FT]::SetProcessDpiAwarenessContext([IntPtr](-4))
$root = 'D:\contribute\fusion_window'
$exe = "$root\build\Release\ui_hello.exe"
$dir = "$root\artifacts\m1_visual\6a0"
New-Item -ItemType Directory -Force -Path $dir | Out-Null

function RunShot([string]$font, [string]$name) {
  Get-Process ui_hello -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 400
  if ([string]::IsNullOrEmpty($font)) { Remove-Item Env:FUSION_UI_FONT -ErrorAction SilentlyContinue }
  else { $env:FUSION_UI_FONT = $font }
  $p = Start-Process -FilePath $exe -PassThru
  $h = [IntPtr]::Zero
  for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "ui_hello exited early ($name), code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
  }
  if ($h -eq [IntPtr]::Zero) { throw "no ui_hello window ($name)" }
  $fg = $false
  for ($i = 0; $i -lt 30; $i++) {
    [void][FT]::SetForegroundWindow($h)
    Start-Sleep -Milliseconds 120
    if ([FT]::GetForegroundWindow() -eq $h) { $fg = $true; break }
    $fgHwnd = [FT]::GetForegroundWindow()
    if ($fgHwnd -ne [IntPtr]::Zero) {
      [uint32]$fgPid = 0
      $fgThread = [FT]::GetWindowThreadProcessId($fgHwnd, [ref]$fgPid)
      $self = [FT]::GetCurrentThreadId()
      if ($fgThread -ne 0 -and $fgThread -ne $self) {
        [void][FT]::AttachThreadInput($self, $fgThread, $true)
        [void][FT]::SetForegroundWindow($h)
        [void][FT]::AttachThreadInput($self, $fgThread, $false)
        Start-Sleep -Milliseconds 150
        if ([FT]::GetForegroundWindow() -eq $h) { $fg = $true; break }
      }
    }
  }
  if (-not $fg) { $p.Kill(); throw "foreground gate failed ($name) - refusing to capture another window (R26)" }
  [uint32]$pid2 = 0
  $tid = [FT]::GetWindowThreadProcessId($h, [ref]$pid2)
  $cur = [FT]::GetCurrentThreadId()
  [void][FT]::AttachThreadInput($cur, $tid, $true); [void][FT]::SetFocus($h); [void][FT]::AttachThreadInput($cur, $tid, $false)
  Start-Sleep -Milliseconds 900
  $r = New-Object FT+RECT; [void][FT]::GetWindowRect($h, [ref]$r)
  $w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
  $bmp = New-Object System.Drawing.Bitmap $w, $ht
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc(); [void][FT]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save((Join-Path $dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  [void][FT]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 700
  $p.Refresh()
  if (-not $p.HasExited) { $p.Kill() }
  return $bmp
}

$sego = RunShot $null 'hello_sego.png'
$yahei = RunShot 'Microsoft YaHei UI' 'hello_yahei.png'
$simsun = RunShot 'SimSun' 'hello_simsun.png'

$d1 = [FontProbe]::Diff($sego, $yahei, (Join-Path $dir 'font_diff_yahei.png'))
$d2 = [FontProbe]::Diff($sego, $simsun, (Join-Path $dir 'font_diff_simsun.png'))
Write-Output ("sego-vs-yahei changed=" + $d1[0] + " of " + ($d1[1] * $d1[2]))
Write-Output ("sego-vs-simsun changed=" + $d2[0] + " of " + ($d2[1] * $d2[2]))
$sego.Dispose(); $yahei.Dispose(); $simsun.Dispose()
if ($d1[0] -gt 0 -and $d2[0] -gt 0) { Write-Output "RESULT PASS"; exit 0 }
Write-Output "RESULT FAIL"
exit 1