$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
function Key([int]$vk,[int]$scan){ [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 70; [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 110 }
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$trace = "$root\artifacts\tmp\trace_before_final.txt"
Remove-Item -LiteralPath $trace -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $trace
$proc = Start-Process -FilePath "$root\artifacts\tmp\before\fusion_window_before.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited -or $proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2200
function Alive([string]$where) {
  $proc.Refresh()
  if ($proc.HasExited) { "  DEAD after $where exit=$($proc.ExitCode)"; exit 0 } else { "  alive after $where" }
}
Alive 'launch'
$h = $proc.MainWindowHandle
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
[E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 300
$x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 180
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 800
Alive 'click'
Key 0x23 0x4F; Alive 'End'
Start-Sleep -Milliseconds 250
Key 0x0D 0x1C; Alive 'Enter'
Start-Sleep -Milliseconds 600
Key 0x4E 0x31; Start-Sleep -Milliseconds 700; Alive 'N'
Key 0x49 0x17; Start-Sleep -Milliseconds 700; Alive 'I'
Start-Sleep -Milliseconds 600
Key 0x1B 0x01
Start-Sleep -Milliseconds 400
Alive 'Esc'
Stop-Process -Id $proc.Id -Force
Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
'  --- trace tail ---'
Get-Content $trace -Tail 12 | ForEach-Object { '  ' + (($_ -split '\] ')[-1]) }