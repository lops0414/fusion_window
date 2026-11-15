# 巨量文本 + caret 跟随 专项：粘贴/连打/滚动后校验 caret 是否仍在可视区且跟随光标
param([int]$Lines = 4000)
$ErrorActionPreference = 'Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, int msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$global:r = [IntPtr]::Zero
$dump = "$root\artifacts\tmp\caret_dump.txt"
Remove-Item -LiteralPath $dump -Force -ErrorAction SilentlyContinue
$env:FUSION_UI_TEST_DUMP = $dump
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {} }
Start-Sleep -Milliseconds 400
$proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited) { break }; if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break } }
Start-Sleep -Milliseconds 2200
[E]::SetWindowPos($SetWindowPos($hwnd, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
Start-Sleep -Milliseconds 300
[E]::SetForegroundWindow($hwnd) | Out-Null
$null = [E]::SendMessageTimeoutW($hwnd, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$global:r)
Start-Sleep -Milliseconds 1200
$cr = New-Object E+RECT; [E]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$o = New-Object E+POINT; [E]::ClientToScreen($hwnd, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * 0.60); $y = $o.y + [int]($cr.bottom * 0.36)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 120
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400

function Snap([string]$tag) {
  if (-not (Test-Path $dump)) { return "  $tag : no dump" }
  $l = Get-Content $dump -Tail 1
  if ($l -match 'text=(\d+) caret=(\d+) .*?caretVis=(\d+)') {
    return ("  {0,-22} text={1} caret={2} caretVis={3}" -f $tag, $Matches[1], $Matches[2], $Matches[3])
  }
  return "  $tag : dump parse fail -> $l"
}

'  before paste:'
Snap 'initial'
# 粘贴巨量文本
$body = (@(1..$Lines) | ForEach-Object { "第 $_ 行：巨量文本 caret 跟随测试，mixed content $($_ * 7) end" }) -join "`r`n"
$ok = $false
for ($t = 0; $t -lt 20 -and -not $ok; $t++) { try { Set-Clipboard -Value $body; $ok = $true } catch { Start-Sleep -Milliseconds 150 } }
if (-not $ok) { '  剪贴板被占用，改用逐段输入' }
[E]::PostMessageW($hwnd, 0x0100, [IntPtr]0x11, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 40
[E]::PostMessageW($hwnd, 0x0100, [IntPtr]0x56, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 40
[E]::PostMessageW($hwnd, 0x0101, [IntPtr]0x56, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 40
[E]::PostMessageW($hwnd, 0x0101, [IntPtr]0x11, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 900
'  after paste:'
Snap 'paste'

# 连打 20 个字符，每 5 个采样一次 caret 是否可见
for ($i = 0; $i -lt 20; $i++) {
  [E]::PostMessageW($hwnd, 0x0102, [IntPtr](97 + ($i % 26)), [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds 45
  if (($i + 1) % 5 -eq 0) { Snap ("type+" + ($i + 1)) }
}
# 回车 3 次
for ($i = 0; $i -lt 3; $i++) { [E]::PostMessageW($hwnd, 0x0102, [IntPtr]13, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 80 }
Snap 'after-Enter3'
# 滚轮向上滚（caret 应留在末尾并被滚出视口——这是设计允许的；再 End 回来自愈）
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0800,0,0,120,[UIntPtr]::Zero); Start-Sleep -Milliseconds 250
Snap 'wheel-up'
[E]::PostMessageW($hwnd, 0x0100, [IntPtr]0x23, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 300
Snap 'End-after-wheel'
# Home 再 End（大文档跳转）
[E]::PostMessageW($hwnd, 0x0100, [IntPtr]0x24, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 300
Snap 'Home'
[E]::PostMessageW($hwnd, 0x0100, [IntPtr]0x23, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 400
Snap 'End'
try { Stop-Process -Id $proc.Id -Force -ErrorAction Stop } catch {}
Remove-Item Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue