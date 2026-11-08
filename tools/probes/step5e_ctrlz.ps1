param([string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe')
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class K {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool ScreenToClient(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
Get-Process -Name ([System.IO.Path]::GetFileNameWithoutExtension($Exe)) -ErrorAction SilentlyContinue | ForEach-Object { try { if ($_.Path -ieq $Exe) { $_.Kill(); $_.WaitForExit(2000) | Out-Null } } catch {} }
$env:FUSION_UI_TEST_DUMP = 'D:\contribute\fusion_window\artifacts\step5e_dump.txt'
Remove-Item -LiteralPath $env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { throw "early exit $($p.ExitCode)" }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
[K]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 800
[K+RECT]$c = New-Object K+RECT; [K]::GetClientRect($h, [ref]$c) | Out-Null
$dpi = [K]::GetDpiForWindow($h); if ($dpi -eq 0) { $dpi = 96 }; $s = $dpi / 96.0
$pt = New-Object K+POINT; $pt.X = [int](700 * $s); $pt.Y = [int](80 * $s)
[K]::ClientToScreen($h, [ref]$pt) | Out-Null; [K]::ScreenToClient($h, [ref]$pt) | Out-Null
$click = [IntPtr]((($pt.Y -shl 16) -bor ($pt.X -band 0xFFFF)))
[K]::PostMessage($h, 0x0200, [IntPtr]0, $click) | Out-Null; Start-Sleep -Milliseconds 60
[K]::PostMessage($h, 0x0201, [IntPtr]1, $click) | Out-Null; Start-Sleep -Milliseconds 80
[K]::PostMessage($h, 0x0202, [IntPtr]0, $click) | Out-Null; Start-Sleep -Milliseconds 700
for($i=0;$i -lt 3;$i++){ [K]::PostMessage($h, 0x0100, [IntPtr]0x11, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 30; [K]::PostMessage($h, 0x0100, [IntPtr]0x5A, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 30; [K]::PostMessage($h, 0x0101, [IntPtr]0x5A, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 60; [K]::PostMessage($h, 0x0101, [IntPtr]0x11, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 60 }
for($i=0;$i -lt 3;$i++){ [K]::PostMessage($h, 0x0100, [IntPtr]0x11, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 30; [K]::PostMessage($h, 0x0100, [IntPtr]0x59, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 30; [K]::PostMessage($h, 0x0101, [IntPtr]0x59, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 60; [K]::PostMessage($h, 0x0101, [IntPtr]0x11, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 60 }
Start-Sleep -Milliseconds 1500
$p.Refresh()
Write-Output "exited=$($p.HasExited) code=$(if ($p.HasExited) { $p.ExitCode } else { 'alive' })"
if (-not $p.HasExited) { [K]::PostMessage($h, 0x0010, [IntPtr]0, [IntPtr]0) | Out-Null; $p.WaitForExit(5000) | Out-Null }