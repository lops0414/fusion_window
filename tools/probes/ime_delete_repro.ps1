param(
  [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
  [string]$Tag = 'release',
  [string]$Scenario = 'all',
  [string]$LogDir = 'D:\contribute\fusion_window\artifacts\tmp'
)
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

function Key([int]$vk,[int]$scan,[int]$holdMs = 60,[int]$gapMs = 80){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $holdMs
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $gapMs
}
function TypeKeys([string]$s){
  foreach ($c in $s.ToCharArray()) {
    $vk = [int][char]([string]$c).ToUpper()
    $scan = switch ($c.ToString().ToUpper()) {
      'N' {0x31} 'I' {0x17} 'H' {0x23} 'A' {0x1E} 'O' {0x18} 'E' {0x12} 'L' {0x26} 'S' {0x1F}
      default { 0 }
    }
    if ($scan -eq 0) { throw "no scan for $c" }
    Key $vk $scan
  }
}
function DumpTail([string]$path,[int]$n = 8){
  if (Test-Path $path) { (Get-Content $path -Tail $n) -join "`n" } else { '<no dump>' }
}

function RunScenario([string]$label,[scriptblock]$steps){
  $log  = Join-Path $LogDir "del_${Tag}_$label.log"
  $dump = Join-Path $LogDir "del_${Tag}_$label.dump"
  Remove-Item -LiteralPath $log,$dump -Force -ErrorAction SilentlyContinue
  $env:FUSION_TSF_LOG = $log
  $env:FUSION_UI_TEST_DUMP = $dump
  Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 500
  $proc = Start-Process -FilePath $Exe -PassThru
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
  & $steps
  Start-Sleep -Milliseconds 500
  $proc.Refresh()
  $respond = $proc.Responding
  $alive = -not $proc.HasExited
  "== [$label] alive=$alive responding=$respond"
  "   dump: " + (DumpTail $dump 1)
  if (Test-Path $log) { "   log tail:"; (Get-Content $log -Tail 12) | ForEach-Object { "     $_" } } else { "   <no tsf log>" }
  if ($alive) { Stop-Process -Id $proc.Id -Force }
  Start-Sleep -Milliseconds 500
  Remove-Item Env:FUSION_TSF_LOG, Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
  return $respond
}

$results = @()

if ($Scenario -in @('all','committed')) {
  $results += RunScenario 'del_committed' {
    Key 0x23 0x4F                       # End
    Start-Sleep -Milliseconds 200
    Key 0x0D 0x1C                       # Enter -> newline
    Start-Sleep -Milliseconds 400
    TypeKeys 'nihao'
    Start-Sleep -Milliseconds 600
    Key 0x20 0x39                       # Space: commit
    Start-Sleep -Milliseconds 600
    TypeKeys 'nihao'
    Start-Sleep -Milliseconds 600
    Key 0x20 0x39
    Start-Sleep -Milliseconds 600
    for ($i=0; $i -lt 4; $i++) { Key 0x08 0x0E; Start-Sleep -Milliseconds 350 }
  }
}

if ($Scenario -in @('all','composing')) {
  $results += RunScenario 'del_composing' {
    Key 0x23 0x4F
    Start-Sleep -Milliseconds 200
    Key 0x0D 0x1C
    Start-Sleep -Milliseconds 400
    TypeKeys 'ni'
    Start-Sleep -Milliseconds 700
    Key 0x08 0x0E                       # Backspace while composing
    Start-Sleep -Milliseconds 500
    Key 0x08 0x0E
    Start-Sleep -Milliseconds 500
    TypeKeys 'hao'
    Start-Sleep -Milliseconds 700
    Key 0x20 0x39
    Start-Sleep -Milliseconds 500
    for ($i=0; $i -lt 2; $i++) { Key 0x08 0x0E; Start-Sleep -Milliseconds 350 }
  }
}

"RESULT " + ($results -join ',')