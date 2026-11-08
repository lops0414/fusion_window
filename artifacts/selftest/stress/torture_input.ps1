# 「全折腾输入框」压测：把输入链路能遇到的操作全跑一遍，每步都校验不卡死、状态自洽。
# 用法： powershell -File torture_input.ps1 -App gallery|demo [-Launches 3]
param(
  [string]$App = 'gallery',
  [int]$Launches = 3
)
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
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, int msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

$root = 'D:\contribute\fusion_window'
$exe = if ($App -eq 'demo') { "$root\build\Release\fusion_window.exe" } else { "$root\build\Release\ui_gallery.exe" }
$procName = if ($App -eq 'demo') { 'fusion_window' } else { 'ui_gallery' }
$results = [System.Collections.Generic.List[string]]::new()
$global:smResult = [IntPtr]::Zero
$global:progress = "$root\artifacts\tmp\torture_progress.txt"
$global:failed = 0

function Kill($p) { try { if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction Stop } } catch { } }
function Alive($p) { $p.Refresh(); return (-not $p.HasExited) }
function Responsive([IntPtr]$h) {
  $r = [IntPtr]::Zero
  $ok = [E]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 800, [ref]$r)
  return [bool]$ok
}
function Dump {
  if (-not (Test-Path $global:dump) ) { return $null }
  $line = Get-Content $global:dump -Tail 1
  if ($line -match 'text=(\d+) caret=(\d+) anchor=(\d+).*?lines=(\d+).*?ime=(\d+) compose=(\d+) focused=(\d+)') {
    # 注意：第二次 -match 会覆盖 $Matches，所以先把结果存进局部变量。
    $t = [int]$Matches[1]; $c = [int]$Matches[2]; $a = [int]$Matches[3]
    $ln = [int]$Matches[4]; $im = [int]$Matches[5]; $cp = [int]$Matches[6]; $fo = [int]$Matches[7]
    $vis = 1
    if ($line -match 'caretVis=(\d+)') { $vis = [int]$Matches[1] }
    return [pscustomobject]@{ text=$t; caret=$c; anchor=$a; lines=$ln; ime=$im; compose=$cp; focused=$fo; caretVis=$vis }
  }
  return $null
}
# 结构性按键：直接投 WM_KEYDOWN/UP（不依赖前台焦点，结果可判定）
function Key([int]$vk, [int]$after = 70) {
  [E]::PostMessageW($global:h, 0x0100, [IntPtr]$vk, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds 30
  [E]::PostMessageW($global:h, 0x0101, [IntPtr]$vk, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds $after
}
# 结构性字符：直接投 WM_CHAR
function Char([char]$c, [int]$after = 40) {
  [E]::PostMessageW($global:h, 0x0102, [IntPtr][int]$c, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds $after
}
# 真键（走 IME）：需要前台
function RealKey([int]$vk, [int]$scan, [int]$after = 120) {
  [E]::SetForegroundWindow($global:h) | Out-Null
  Start-Sleep -Milliseconds 40
  [E]::keybd_event([byte]$vk, [byte]$scan, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 40
  [E]::keybd_event([byte]$vk, [byte]$scan, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds $after
}
function Ctrl([int]$vk) {
  [E]::PostMessageW($global:h, 0x0100, [IntPtr]0x11, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds 30
  Key $vk 60
  [E]::PostMessageW($global:h, 0x0101, [IntPtr]0x11, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds 60
}
function Progress([string]$text) {
  Add-Content -LiteralPath $global:progress -Value ($text) -Encoding UTF8
}
function Phase([string]$name, [scriptblock]$body) {
  Progress ("phase-start " + $name)
  $p = $scriptblock  # unused placeholder for readability
  & $body
  $d = Dump
  $ok = (Alive $global:proc) -and (Responsive $global:h)
  $consistent = $true
  if ($d) {
    if ($d.caret -gt $d.text) { $consistent = $false }
    if ($d.focused -ne 1) { $consistent = $false }
  } else { $consistent = $false }
  if (-not ($ok -and $consistent)) {
    $global:failed++
    $results.Add(("FAIL {0,-18} alive={1} responsive={2} dump={3}" -f $name, (Alive $global:proc), (Responsive $global:h), ($d | Out-String).Trim()))
  } else {
    $results.Add(("ok   {0,-18} text={1} caret={2} lines={3} compose={4}" -f $name, $d.text, $d.caret, $d.lines, $d.compose))
  }
  Progress ("phase-end " + $name + " failed=" + $global:failed)
}

for ($launch = 1; $launch -le $Launches; $launch++) {
  Get-Process $procName -ErrorAction SilentlyContinue | ForEach-Object { Kill $_ }
  Start-Sleep -Milliseconds 500
  $global:dump = "$root\artifacts\tmp\torture_${App}_$launch.txt"
  $global:progress = "$root\artifacts\tmp\torture_progress_${App}_$launch.txt"
  Remove-Item -LiteralPath $global:progress -Force -ErrorAction SilentlyContinue
  $trace = "$root\artifacts\tmp\torture_${App}_trace_$launch.txt"
  Remove-Item -LiteralPath $global:dump,$trace -Force -ErrorAction SilentlyContinue
  $env:FUSION_TSF_LOG = $trace
  $env:FUSION_UI_TEST_DUMP = $global:dump
  $global:stderr = "$root\artifacts\tmp\torture_${App}_stderr_$launch.txt"
  Remove-Item -LiteralPath $global:stderr -Force -ErrorAction SilentlyContinue
  $global:proc = Start-Process -FilePath $exe -PassThru -RedirectStandardError $global:stderr
  $hwnd = [IntPtr]::Zero
  for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 200; $global:proc.Refresh()
    if ($global:proc.HasExited) { break }
    if ($global:proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $global:proc.MainWindowHandle; break }
  }
  if ($hwnd -eq [IntPtr]::Zero) {
    $results.Add("launch $launch : 拿不到窗口句柄（exited=$($global:proc.HasExited)）")
    if (Test-Path $global:stderr) { $results.Add('  stderr: ' + ((Get-Content $global:stderr -Raw) -replace "`r?`n", ' | ')) }
    $global:failed++; Kill $global:proc; continue
  }
  $global:h = $hwnd
  Start-Sleep -Milliseconds 2200
  $global:h = $global:proc.MainWindowHandle
  [E]::SetWindowPos($global:h, [IntPtr]::Zero, 40, 40, 0, 0, 0x0001 -bor 0x0004) | Out-Null
  Start-Sleep -Milliseconds 300
  [E]::SetForegroundWindow($global:h) | Out-Null
  if ($App -ne 'demo') {
    $null = [E]::SendMessageTimeoutW($global:h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$global:smResult)
    Start-Sleep -Milliseconds 1100
  }
  $cr = New-Object E+RECT; [E]::GetClientRect($global:h, [ref]$cr) | Out-Null
  $o = New-Object E+POINT; [E]::ClientToScreen($global:h, [ref]$o) | Out-Null
  $fx = 0.60; $fy = 0.36
  if ($App -eq 'demo') { $fx = 0.785; $fy = 0.394 }
  $focused = $false
  foreach ($y in @($fy, 0.30, 0.42, 0.24, 0.48)) {
    $x = $o.x + [int]($cr.right * $fx); $yy = $o.y + [int]($cr.bottom * $y)
    [E]::SetCursorPos($x, $yy) | Out-Null; Start-Sleep -Milliseconds 90
    [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
    [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 280
    $d = Dump
    if ($d -and $d.focused -eq 1) { $focused = $true; break }
  }
  if (-not $focused) {
    # 命中扫描偶发失败（页面还在布局/前台被抢）：重试一轮再判失败。
    Start-Sleep -Milliseconds 800
    foreach ($yy2 in @(0.34, 0.38, 0.40, 0.32)) {
      $x2 = $o.x + [int]($cr.right * $fx); $y2 = $o.y + [int]($cr.bottom * $yy2)
      [E]::SetCursorPos($x2, $y2) | Out-Null; Start-Sleep -Milliseconds 120
      [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
      [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 350
      $d2 = Dump
      if ($d2 -and $d2.focused -eq 1) { $focused = $true; break }
    }
  }
  if (-not $focused) { $results.Add("launch $launch : 未命中输入框"); $global:failed++; Kill $global:proc; continue }
  $results.Add("launch $launch : 已聚焦")
  Key 0x23   # End
  Phase 'A:连打合成' {
    foreach ($k in @(@(0x4E,0x31), @(0x49,0x17), @(0x48,0x23), @(0x41,0x1E), @(0x4F,0x18))) { RealKey $k[0] $k[1] 90 }
    RealKey 0x20 0x39 150   # Space 上屏
  }
  Phase 'B:合成中退格' {
    RealKey 0x4E 0x31 90
    RealKey 0x49 0x17 90
    Key 0x08 120
    Key 0x08 120
    RealKey 0x1B 0x01 150   # Esc 取消
  }
  Phase 'C:退格风暴' {
    Key 0x23 60
    for ($i = 0; $i -lt 10; $i++) { Key 0x08 40 }
  }
  Phase 'D:撤销重做' {
    Ctrl 0x5A; Ctrl 0x5A; Ctrl 0x5A
    Ctrl 0x59; Ctrl 0x59; Ctrl 0x59
  }
  Phase 'E:连续回车' {
    Key 0x23 40
    Key 0x0D 60; Key 0x0D 60; Key 0x0D 60
    Char "`r" 60
  }
  Phase 'F:选区删除' {
    Key 0x24 60            # Home
    Key 0x23 60            # End
    Ctrl 0x41              # Ctrl+A
    Key 0x2E 120           # Delete
  }
  Phase 'G:粘贴长文本' {
    $body = (@(1..200) | ForEach-Object { "第 $_ 行：粘贴压力测试，含中英文 mixed text 12345" }) -join "`r`n"
    $copied = $false
    for ($t = 0; $t -lt 20 -and -not $copied; $t++) {
      try { Set-Clipboard -Value $body; $copied = $true } catch { Start-Sleep -Milliseconds 150 }
    }
    if (-not $copied) { $global:results.Add('WARN 剪贴板占用，跳过粘贴相位') }
    Start-Sleep -Milliseconds 200
    Ctrl 0x56
    Start-Sleep -Milliseconds 500
    Key 0x23 100
  }
  Phase 'H:方向键与翻页' {
    foreach ($vk in @(0x26,0x26,0x28,0x28,0x21,0x22,0x24,0x23)) { Key $vk 60 }
  }
  Phase 'I:切页往返' {
    if ($App -ne 'demo') {
      $null = [E]::SendMessageTimeoutW($global:h, (0x8000 + 0x70), [IntPtr]0, [IntPtr]::Zero, 0x0002, 1500, [ref]$global:smResult)
      Start-Sleep -Milliseconds 700
      $null = [E]::SendMessageTimeoutW($global:h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$global:smResult)
      Start-Sleep -Milliseconds 800
      $x = $o.x + [int]($cr.right * $fx); $yy = $o.y + [int]($cr.bottom * $fy)
      [E]::SetCursorPos($x, $yy) | Out-Null; Start-Sleep -Milliseconds 100
      [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
      [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400
      Key 0x23 60
      RealKey 0x4E 0x31 120
    } else {
      Key 0x23 60
      RealKey 0x4E 0x31 120
    }
  }
  Phase 'J:失焦复焦' {
    [E]::SetCursorPos($o.x + 60, $o.y + 400) | Out-Null
    Start-Sleep -Milliseconds 100
    [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
    [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 300
    $x = $o.x + [int]($cr.right * $fx); $yy = $o.y + [int]($cr.bottom * $fy)
    [E]::SetCursorPos($x, $yy) | Out-Null; Start-Sleep -Milliseconds 100
    [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
    [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400
    Key 0x23 60
    RealKey 0x41 0x1E 120
  }
  Phase 'L:巨量文本caret' {
    # 超巨量文本：粘贴 3000 行 → 连打 → 回车 → 滚轮 → End，caret 必须始终在可视区。
    # caretVis 由控件自己算（本帧到底画不画光标），比截图判读可靠。
    $big = (@(1..3000) | ForEach-Object { "第 $_ 行：巨量文本 caret 跟随，mixed $($_ * 3) end" }) -join "`r`n"
    $ok2 = $false
    for ($t = 0; $t -lt 20 -and -not $ok2; $t++) { try { Set-Clipboard -Value $big; $ok2 = $true } catch { Start-Sleep -Milliseconds 150 } }
    if ($ok2) {
      Ctrl 0x56
      Start-Sleep -Milliseconds 900
    }
    Key 0x23 80
    for ($i = 0; $i -lt 10; $i++) { [E]::PostMessageW($global:h, 0x0102, [IntPtr](97 + $i), [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 60 }
    Start-Sleep -Milliseconds 300
    $d1 = Dump
    if (-not $d1 -or $d1.caretVis -ne 1) {
      $global:failed++
      $results.Add('FAIL L:巨量文本caret 连打后 caret 不可见 dump=' + ($d1 | Out-String).Trim())
    } else {
      $results.Add('ok   L:巨量文本caret 连打后 caret 可见 text=' + $d1.text)
    }
    Key 0x0D 100; Key 0x0D 100
    Start-Sleep -Milliseconds 300
    [E]::SetCursorPos($global:h - $global:h, 0) | Out-Null
    $d2 = Dump
    if (-not $d2 -or $d2.caretVis -ne 1) {
      $global:failed++
      $results.Add('FAIL L:巨量文本caret 回车后 caret 不可见 dump=' + ($d2 | Out-String).Trim())
    } else {
      $results.Add('ok   L:巨量文本caret 回车后 caret 可见 text=' + $d2.text)
    }
    Key 0x23 200
    Start-Sleep -Milliseconds 300
    $d3 = Dump
    if (-not $d3 -or $d3.caretVis -ne 1) {
      $global:failed++
      $results.Add('FAIL L:巨量文本caret End 后 caret 不可见 dump=' + ($d3 | Out-String).Trim())
    } else {
      $results.Add('ok   L:巨量文本caret End 后 caret 可见 text=' + $d3.text)
    }
  }
  Phase 'K:空闲后再输入' {
    Start-Sleep -Milliseconds 3000
    Key 0x23 60
    RealKey 0x4E 0x31 120
    RealKey 0x49 0x17 120
  }
  Kill $global:proc
  Start-Sleep -Milliseconds 300
}
Remove-Item Env:FUSION_TSF_LOG,Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
Get-Process $procName -ErrorAction SilentlyContinue | ForEach-Object { Kill $_ }
$results | ForEach-Object { '  ' + $_ }
'  ===== 结果：' + $(if ($global:failed -eq 0) { '全部通过' } else { "$global:failed 项失败" }) + ' ====='
if ($global:failed -ne 0) { exit 1 }