param([string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe', [int[]]$Pages = @(0, 4, 13))
$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class PE {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint t, out IntPtr r);
}
"@
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); Start-Sleep -Milliseconds 300 }
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 2500
[PE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[PE]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 700
foreach ($pg in $Pages) {
  $r = [IntPtr]::Zero
  [PE]::SendMessageTimeoutW($h, 0x8070, [IntPtr]$pg, [IntPtr]::Zero, 0x0002, 1500, [ref]$r) | Out-Null
  Start-Sleep -Milliseconds 900
  $wr = New-Object PE+RECT
  [PE]::GetWindowRect($h, [ref]$wr) | Out-Null
  $w = $wr.right - $wr.left; $ht = $wr.bottom - $wr.top
  $bmp = New-Object System.Drawing.Bitmap $w, $ht
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($wr.left, $wr.top, 0, 0, $bmp.Size)
  $out = "$root\artifacts\frames_ime\surf_page_$pg.png"
  $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose()
  Write-Host "page $pg -> $out"
}
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'