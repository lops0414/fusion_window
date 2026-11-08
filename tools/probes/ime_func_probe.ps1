param(
  [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
  [string]$Tag = 'release',
  [int]$Deletes = 3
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
function Key([int]$vk,[int]$scan,[int]$hold = 55,[int]$gap = 90){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $hold
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $gap
}
$scanMap = @{ 'N' = 0x31; 'I' = 0x17; 'H' = 0x23; 'A' = 0x1E; 'O' = 0x18 }
function TypeKeys([string]$s){ foreach ($c in $s.ToCharArray()) { $u = $c.ToString().ToUpper(); if (-not $scanMap.ContainsKey($u)) { throw "scan $c" }; Key ([int][char]$u) $scanMap[$u] } }
function Shot([string]$p){ & $py -c "from PIL import ImageGrab; ImageGrab.grab(all_screens=True).save(r'$p')" }

$log  = "$root\artifacts\tmp\func_${Tag}.log"
$dump = "$root\artifacts\tmp\func_${Tag}.dump"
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
Start-Sleep -Milliseconds 300
[E]::SetCursorPos(($o.x + [int]($cr.right * 0.785)), ($o.y + [int]($cr.bottom * 0.394))) | Out-Null
Start-Sleep -Milliseconds 200
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 70
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 700
Key 0x23 0x4F   # End
Start-Sleep -Milliseconds 200
Key 0x0D 0x1C   # Enter -> newline
Start-Sleep -Milliseconds 400

# round 1: compose and commit 你好
$mark1 = (Get-Content $log).Count
TypeKeys 'nihao'; Start-Sleep -Milliseconds 700
Key 0x20 0x39; Start-Sleep -Milliseconds 700
$seg1 = Get-Content $log | Select-Object -Skip $mark1
"round1 SetText=" + (($seg1 | Where-Object { $_ -match 'SetText |InsertTextAtSelection' }).Count)
"  dump1: " + (Get-Content $dump -Tail 1)

# delete characters
for ($i=0; $i -lt $Deletes; $i++) { Key 0x08 0x0E; Start-Sleep -Milliseconds 400 }
"  dump2 after delete: " + (Get-Content $dump -Tail 1)

# round 2: compose again -- if TSF is wedged, keys land as latin (no SetText, no composing)
$mark2 = (Get-Content $log).Count
TypeKeys 'nihao'; Start-Sleep -Milliseconds 900
$seg2 = Get-Content $log | Select-Object -Skip $mark2
"round2 SetText=" + (($seg2 | Where-Object { $_ -match 'SetText |InsertTextAtSelection' }).Count)
"  dump3: " + (Get-Content $dump -Tail 1)
Shot "$root\artifacts\tmp\func_${Tag}_composing.png"
Key 0x20 0x39; Start-Sleep -Milliseconds 700
"  dump4 committed: " + (Get-Content $dump -Tail 1)
Shot "$root\artifacts\tmp\func_${Tag}_committed.png"
$proc.Refresh()
"responding=" + $proc.Responding
Stop-Process -Id $proc.Id -Force
Remove-Item Env:FUSION_TSF_LOG, Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue