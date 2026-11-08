param(
  [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
  [string]$Tag = 'release',
  [string]$Only = ''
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
$root = 'D:\contribute\fusion_window'
$py = 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe'

function Key([int]$vk,[int]$scan,[int]$hold = 45,[int]$gap = 55){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $hold
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $gap
}
function Combo([int]$vk,[int]$scan){
  [E]::keybd_event(0x11,0x1D,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
  Key $vk $scan
  [E]::keybd_event(0x11,0x1D,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
}
function TypeKeys([string]$s){
  foreach ($c in $s.ToCharArray()) {
    $vk = [int][char]([string]$c).ToUpper()
    $scan = switch ($c.ToString().ToUpper()) {
      'N' {0x31} 'I' {0x17} 'H' {0x23} 'A' {0x1E} 'O' {0x18} 'E' {0x12} 'L' {0x26} 'S' {0x1F} 'U' {0x16} 'Z' {0x2C}
      default { 0 }
    }
    if ($scan -eq 0) { throw "no scan for $c" }
    Key $vk $scan
  }
}
function DumpLine([string]$path){
  if (Test-Path $path) { Get-Content $path -Tail 1 } else { '<none>' }
}
function Stat([string]$dump){
  $l = DumpLine $dump
  $text = if ($l -match 'text=(\d+)') { $Matches[1] } else { '?' }
  $caret = if ($l -match 'caret=(\d+)') { $Matches[1] } else { '?' }
  $compose = if ($l -match 'compose=(\d+)') { $Matches[1] } else { '?' }
  $ime = if ($l -match 'ime=(\d+)') { $Matches[1] } else { '?' }
  "text=$text caret=$caret compose=$compose ime=$ime"
}

function Run([string]$label,[scriptblock]$steps){
  $log  = "$root\artifacts\tmp\stress_${Tag}_$label.log"
  $dump = "$root\artifacts\tmp\stress_${Tag}_$label.dump"
  Remove-Item -LiteralPath $log,$dump -Force -ErrorAction SilentlyContinue
  $env:FUSION_TSF_LOG = $log
  $env:FUSION_UI_TEST_DUMP = $dump
  Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 600
  $proc = Start-Process -FilePath $Exe -PassThru
  for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
  Start-Sleep -Milliseconds 2200
  $h = $proc.MainWindowHandle
  $cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
  $o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
  [E]::SetForegroundWindow($h) | Out-Null
  Start-Sleep -Milliseconds 300
  $x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
  [E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 180
  [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 70
  [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 700
  $before = Stat $dump
  & $steps
  Start-Sleep -Milliseconds 400
  $alive = $true
  try { $proc.Refresh() } catch { $alive = $false }
  $resp = if ($alive) { $proc.Responding } else { 'dead' }
  Write-Host ("== [{0}] responding={1}  before[{2}] after[{3}]" -f $label, $resp, $before, (Stat $dump))
  if ($resp -eq $false) {
    & $py -c "from PIL import ImageGrab; ImageGrab.grab(all_screens=True).save(r'$root\artifacts\tmp\stress_${Tag}_$label.png')"
    Write-Host "!! HANG detected in $label"
  }
  if (Test-Path $log) { Write-Host ("   log lines=" + (Get-Content $log).Count) }
  if ($alive -and $proc.HasExited -eq $false) { Stop-Process -Id $proc.Id -Force }
  Start-Sleep -Milliseconds 500
  Remove-Item Env:FUSION_TSF_LOG, Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
  if ($resp -eq $false) { return $false }
  return $true
}

$scenarios = [ordered]@{}
$scenarios['rapid_back'] = {
  Key 0x23 0x4F; Start-Sleep -Milliseconds 150
  Key 0x0D 0x1C; Start-Sleep -Milliseconds 300
  TypeKeys 'nihao'; Start-Sleep -Milliseconds 500; Key 0x20 0x39; Start-Sleep -Milliseconds 500
  TypeKeys 'nihao'; Start-Sleep -Milliseconds 500; Key 0x20 0x39; Start-Sleep -Milliseconds 500
  for ($i=0; $i -lt 12; $i++) { Key 0x08 0x0E 25 35 }
}
$scenarios['past_composition'] = {
  Key 0x23 0x4F; Start-Sleep -Milliseconds 150
  Key 0x0D 0x1C; Start-Sleep -Milliseconds 300
  TypeKeys 'nihao'; Start-Sleep -Milliseconds 600; Key 0x20 0x39; Start-Sleep -Milliseconds 600
  TypeKeys 'nihao'; Start-Sleep -Milliseconds 700
  for ($i=0; $i -lt 10; $i++) { Key 0x08 0x0E 25 40 }
}
$scenarios['delete_key'] = {
  Key 0x23 0x4F; Start-Sleep -Milliseconds 150
  Key 0x0D 0x1C; Start-Sleep -Milliseconds 300
  TypeKeys 'nihao'; Start-Sleep -Milliseconds 500; Key 0x20 0x39; Start-Sleep -Milliseconds 500
  Key 0x23 0x4F; Start-Sleep -Milliseconds 200
  Key 0x24 0x47; Start-Sleep -Milliseconds 200
  for ($i=0; $i -lt 6; $i++) { Key 0x2E 0x53 25 40 }
}
$scenarios['back_only'] = {
  Key 0x23 0x4F; Start-Sleep -Milliseconds 150
  Key 0x0D 0x1C; Start-Sleep -Milliseconds 300
  for ($i=0; $i -lt 20; $i++) { Key 0x08 0x0E 25 30 }
}
$scenarios['undo_redo'] = {
  Key 0x23 0x4F; Start-Sleep -Milliseconds 150
  Key 0x0D 0x1C; Start-Sleep -Milliseconds 300
  TypeKeys 'nihao'; Start-Sleep -Milliseconds 500; Key 0x20 0x39; Start-Sleep -Milliseconds 500
  for ($i=0; $i -lt 4; $i++) { Key 0x08 0x0E 25 40 }
  for ($i=0; $i -lt 4; $i++) { Combo 0x5A 0x2C }
  for ($i=0; $i -lt 2; $i++) { Combo 0x59 0x15 }
  for ($i=0; $i -lt 3; $i++) { Key 0x08 0x0E 25 40 }
}

$allOk = $true
foreach ($k in $scenarios.Keys) {
  if ($Only -and $Only -ne $k) { continue }
  $allOk = (Run $k $scenarios[$k]) -and $allOk
  Start-Sleep -Milliseconds 800
}
"OVERALL " + $(if ($allOk) { 'ok' } else { 'HANG' })