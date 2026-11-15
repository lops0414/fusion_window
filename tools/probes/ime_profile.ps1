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
function Key([int]$vk,[int]$scan){ [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60; [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80 }

function Scenario([string]$label, [hashtable]$flags) {
  foreach ($k in @('FUSION_IME_NO_SYNC','FUSION_IME_NO_CARET','FUSION_IME_NO_NOTIFY','FUSION_IME_NO_TXT','FUSION_IME_NO_SEL','FUSION_IME_NO_LAYOUT')) { Remove-Item "Env:$k" -ErrorAction SilentlyContinue }
  foreach ($k in $flags.Keys) { Set-Item "Env:$k" $flags[$k] }
  $log = "$root\artifacts\tmp\prof_$label.txt"
  $dump = "$root\artifacts\tmp\profdump_$label.txt"
  Remove-Item -LiteralPath $log,$dump -Force -ErrorAction SilentlyContinue
  $env:FUSION_TSF_LOG = $log
  $env:FUSION_UI_TEST_DUMP = $dump
  Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 400
  $proc = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
  for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
  Start-Sleep -Milliseconds 2200
  $h = $proc.MainWindowHandle
  $cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
  $o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
  [E]::SetForegroundWindow($h) | Out-Null
  Start-Sleep -Milliseconds 350
  $x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
  [E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 180
  [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 70
  [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 700
  Key 0x23 0x4F
  Start-Sleep -Milliseconds 250
  Key 0x0D 0x1C
  Start-Sleep -Milliseconds 400
  $keys = @(@(0x4E,0x31,'N'), @(0x49,0x17,'I'), @(0x48,0x23,'H'), @(0x41,0x1E,'A'), @(0x4F,0x18,'O'))
  $profile = @()
  foreach ($k in $keys) {
    $mark = (Get-Content $log).Count
    Key $k[0] $k[1]
    Start-Sleep -Milliseconds 700
    $seg = Get-Content $log | Select-Object -Skip $mark
    $w = ($seg | Where-Object { $_ -match 'SetText |InsertTextAtSelection' }).Count
    $profile += ('{0}={1}' -f $k[2], $w)
  }
  $d = if (Test-Path $dump) { (Get-Content $dump -Tail 1) } else { '' }
  $textLen = if ($d -match 'text=(\d+)') { $Matches[1] } else { '?' }
  '  [' + $label + '] ' + ($profile -join ' ') + '  text=' + $textLen
  Stop-Process -Id $proc.Id -Force
  Start-Sleep -Milliseconds 600
  Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
  Remove-Item Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
}

Scenario 'base_r1' @{}
Scenario 'base_r2' @{}
Scenario 'nocaret_r1' @{ FUSION_IME_NO_CARET = '1' }
Scenario 'nocaret_r2' @{ FUSION_IME_NO_CARET = '1' }
Scenario 'base_r3' @{}