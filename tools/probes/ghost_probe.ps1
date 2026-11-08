param([string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe', [string]$Mode = 'kill')
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public class GE {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  public static List<string> Find(string needle) {
    var found = new List<string>();
    EnumWindows((h, l) => {
      var sb = new StringBuilder(512);
      GetWindowTextW(h, sb, 512);
      string t = sb.ToString();
      if (t.Contains(needle)) {
        uint pid; GetWindowThreadProcessId(h, out pid);
        found.Add(string.Format("hwnd=0x{0:X} pid={1} visible={2} hung={3} title='{4}'",
          h.ToInt64(), pid, IsWindowVisible(h), IsHungAppWindow(h), t));
      }
      return true;
    }, IntPtr.Zero);
    return found;
  }
}
"@
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); Start-Sleep -Milliseconds 300 }
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 2000
Write-Host ("mode={0} pid={1} hwnd=0x{2:X}" -f $Mode, $p.Id, $h.ToInt64())

if ($Mode -eq 'kill') { $p.Kill(); $p.WaitForExit(3000) | Out-Null }
else { [GE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null; $p.WaitForExit(3000) | Out-Null }
Start-Sleep -Milliseconds 700

Write-Host '--- 之后仍在屏幕上的同名窗口 ---'
$left = [GE]::Find('Gallery Dev')
if ($left.Count -eq 0) { Write-Host '  (none)' } else { $left | ForEach-Object { Write-Host ('  ' + $_) } }
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'