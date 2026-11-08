param([string]$Exe='D:\contribute\fusion_window\build\Release\ui_hello.exe')
$ErrorActionPreference='Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class HQ {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);
}
"@
Get-Process ui_hello -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(2000)|Out-Null }
$p=Start-Process -FilePath $Exe -PassThru
$h=[IntPtr]::Zero
for($i=0;$i -lt 150;$i++){ Start-Sleep -Milliseconds 100; $p.Refresh(); if($p.HasExited){throw 'early exit'}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
Start-Sleep -Milliseconds 1000
$probe=New-Object HQ+RECT; [HQ]::GetWindowRect($h,[ref]$probe)|Out-Null
[HQ]::SetThreadDpiAwarenessContext([IntPtr](-4))|Out-Null
[HQ]::SetForegroundWindow($h)|Out-Null
$c=New-Object HQ+RECT; [HQ]::GetClientRect($h,[ref]$c)|Out-Null
$w=$c.right; $ht=$c.bottom
# ??????? (260,192)????????? DPI ??
$x=[int]($w*0.5); $y=[int]($ht*192/360.0)
$lp=[IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
$sw=[System.Diagnostics.Stopwatch]::StartNew()
[HQ]::PostMessageW($h,0x0201,[IntPtr]1,$lp)|Out-Null
Start-Sleep -Milliseconds 40
[HQ]::PostMessageW($h,0x0202,[IntPtr]0,$lp)|Out-Null
$closed=$false
for($i=0;$i -lt 100;$i++){ Start-Sleep -Milliseconds 20; $p.Refresh(); if($p.HasExited){$closed=$true;break} }
$sw.Stop()
"client=${w}x${ht} quitClick=($x,$y) closeMs=$($sw.ElapsedMilliseconds) exited=$closed"
if(-not $closed){$p.Kill(); exit 1}
exit 0
