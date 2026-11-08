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
$log = "$root\artifacts\tmp\ime_trace4.txt"
$dump = "$root\artifacts\tmp\dump_trace4.txt"
Remove-Item -LiteralPath $log,$dump -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $log
$env:FUSION_UI_TEST_DUMP = $dump
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$proc = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2500
$h = $proc.MainWindowHandle
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
[E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 200
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 900
function Key([int]$vk,[int]$scan){ [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60; [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80 }
function Run([string]$name, [scriptblock]$keys) {
  $mark = 0
  if (Test-Path $log) { $mark = (Get-Content $log).Count }
  & $keys
  Start-Sleep -Milliseconds 1200
  '  === ' + $name + ' ==='
  Get-Content $log | Select-Object -Skip $mark | ForEach-Object { ($_ -replace '^.*\] ', '') } | Where-Object { $_ -match 'GetSelection ->|OnStartComposition|SetText |InsertTextAtSelection|OnUpdateComposition|OnEndComposition|GetTextExt' } | ForEach-Object { '    ' + $_ }
  '    dump: ' + ((Get-Content $dump -Tail 1) -replace '^.*TextInput::DumpMultilineScrollState\(void\) const\] ', '')
  Key 0x1B 0x01
  Start-Sleep -Milliseconds 400
}
Run '测试C：只按 End（光标在文末 76，同一行有字）再敲 N' { Key 0x23 0x4F; Start-Sleep -Milliseconds 300; Key 0x4E 0x31 }
Run '测试D：空行里敲 N（上一步 Esc 后光标停在 76；先按 End 再回车）' { Key 0x23 0x4F; Start-Sleep -Milliseconds 200; Key 0x0D 0x1C; Start-Sleep -Milliseconds 400; Key 0x4E 0x31 }
Run '测试E：在空行上再敲一次 N（第二次）' { Key 0x4E 0x31 }
Run '测试F：在空行上敲第三次' { Key 0x49 0x17 }
Stop-Process -Id $proc.Id -Force
Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
Remove-Item Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
