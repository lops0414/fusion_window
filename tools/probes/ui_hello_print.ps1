param([string]$Exe='D:\contribute\fusion_window\build\Release\ui_hello.exe',[string]$Out='D:\contribute\fusion_window\artifacts\tmp\ui_hello_print.png')
$ErrorActionPreference='Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class PW {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
}
"@
Get-Process ui_hello -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(2000)|Out-Null }
$p=Start-Process -FilePath $Exe -PassThru
$h=[IntPtr]::Zero
for($i=0;$i -lt 150;$i++){ Start-Sleep -Milliseconds 100; $p.Refresh(); if($p.HasExited){throw 'early exit'}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
Start-Sleep -Milliseconds 1500
$r=New-Object PW+RECT; [PW]::GetWindowRect($h,[ref]$r)|Out-Null
$c=New-Object PW+RECT; [PW]::GetClientRect($h,[ref]$c)|Out-Null
$w=$r.right-$r.left; $ht=$r.bottom-$r.top
"window=$($r.left),$($r.top) ${w}x${ht} client=$($c.right)x$($c.bottom)"
Add-Type -AssemblyName System.Drawing
$bmp=New-Object System.Drawing.Bitmap($w,$ht)
$g=[System.Drawing.Graphics]::FromImage($bmp)
$hdc=$g.GetHdc()
$ok=[PW]::PrintWindow($h,$hdc,2)
$g.ReleaseHdc($hdc); $g.Dispose()
$bmp.Save($Out,[System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
"print=$ok out=$Out"
[PW]::PostMessageW($h,0x10,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null
for($i=0;$i -lt 100;$i++){ Start-Sleep -Milliseconds 20; $p.Refresh(); if($p.HasExited){break} }
if(-not $p.HasExited){$p.Kill()}
