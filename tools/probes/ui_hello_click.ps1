param([string]$Exe='D:\contribute\fusion_window\build\Release\ui_hello.exe')
$ErrorActionPreference='Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class HC {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);
}
"@
Get-Process ui_hello -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(2000)|Out-Null }
$p=Start-Process -FilePath $Exe -PassThru
$h=[IntPtr]::Zero
for($i=0;$i -lt 150;$i++){ Start-Sleep -Milliseconds 100; $p.Refresh(); if($p.HasExited){throw 'early exit'}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
Start-Sleep -Milliseconds 1200
$probe=New-Object HC+RECT; [HC]::GetWindowRect($h,[ref]$probe)|Out-Null
[HC]::SetThreadDpiAwarenessContext([IntPtr](-4))|Out-Null
[HC]::SetForegroundWindow($h)|Out-Null
$c=New-Object HC+RECT; [HC]::GetClientRect($h,[ref]$c)|Out-Null
$w=$c.right; $ht=$c.bottom
# ?????? (260,136)?200% DPI -> ????? (520,272)
$x=[int]($w*0.5); $y=[int]($ht*136/360.0)
$lp=[IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
$sb=New-Object System.Text.StringBuilder 256
[HC]::GetWindowTextW($h,$sb,256)|Out-Null
$before=$sb.ToString()
[HC]::PostMessageW($h,0x0201,[IntPtr]1,$lp)|Out-Null
Start-Sleep -Milliseconds 60
[HC]::PostMessageW($h,0x0202,[IntPtr]0,$lp)|Out-Null
Start-Sleep -Milliseconds 400
$sb=New-Object System.Text.StringBuilder 256
[HC]::GetWindowTextW($h,$sb,256)|Out-Null
$after=$sb.ToString()
"client=${w}x${ht} click=($x,$y) before='$before' after='$after' changed=$($after -ne $before)"
$sw=[System.Diagnostics.Stopwatch]::StartNew()
[HC]::PostMessageW($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null
$closed=$false
for($i=0;$i -lt 100;$i++){ Start-Sleep -Milliseconds 20; $p.Refresh(); if($p.HasExited){$closed=$true;break} }
$sw.Stop()
"closeMs=$($sw.ElapsedMilliseconds) exited=$closed"
if(-not $closed){$p.Kill(); exit 1}
if($after -eq $before){exit 2}
exit 0
