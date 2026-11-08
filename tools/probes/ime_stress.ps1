$ErrorActionPreference = 'Continue'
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
function Key([int]$vk,[int]$scan,[int]$hold = 60,[int]$after = 90){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $hold
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $after
}
function CtrlKey([int]$vk,[int]$scan){
  [E]::keybd_event(0x11,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
  [E]::keybd_event(0x11,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 90
}
$crashLog = "$root\artifacts\tmp\stress_result.txt"
Remove-Item -LiteralPath $crashLog -Force -ErrorAction SilentlyContinue
$lines = @()
for ($launch = 1; $launch -le 6; $launch++) {
  Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 600
  $proc = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
  for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited -or $proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
  Start-Sleep -Milliseconds 2000
  $h = $proc.MainWindowHandle
  if ($proc.HasExited -or $h -eq [IntPtr]::Zero) { $lines += "launch $launch : 启动失败 exit=$($proc.ExitCode)"; continue }
  $cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
  $o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
  [E]::SetForegroundWindow($h) | Out-Null
  Start-Sleep -Milliseconds 300
  $x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
  [E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 150
  [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 600
  $died = $false; $step = ''
  for ($cycle = 1; $cycle -le 10 -and -not $died; $cycle++) {
    $step = "c$cycle-End";    Key 0x23 0x4F 40 80
    $step = "c$cycle-Enter";  Key 0x0D 0x1C 40 140
    foreach ($k in @(@(0x4E,0x31), @(0x49,0x17), @(0x48,0x23), @(0x41,0x1E), @(0x4F,0x18))) {
      $step = "c$cycle-key"; Key $k[0] $k[1] 40 130
      $proc.Refresh(); if ($proc.HasExited) { $died = $true; break }
    }
    if ($died) { break }
    $step = "c$cycle-Esc";     Key 0x1B 0x01 40 120
    $step = "c$cycle-Back";    Key 0x08 0x0E 40 120
    $step = "c$cycle-Undo";    CtrlKey 0x5A 0x2C
    $proc.Refresh(); if ($proc.HasExited) { $died = $true }
  }
  if ($died) {
    $lines += "launch $launch : 崩溃于 $step exit=$($proc.ExitCode)"
  } else {
    $lines += "launch $launch : 存活（10 轮 = 50 键合成 + 撤销）"
    Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
  }
  Start-Sleep -Milliseconds 500
}
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
[System.IO.File]::WriteAllText($crashLog, ($lines -join "`r`n"), (New-Object System.Text.UTF8Encoding($false)))
$lines | ForEach-Object { '  ' + $_ }