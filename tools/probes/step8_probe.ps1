param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_step8_test.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\step8',
    [int]$SettleMs = 1600
)
# v2 第 8 步探针：真实 HWND + 真实窗口消息（WM_* 投递到同一窗口过程）。
#   · DPI 感知：逻辑 DIP * GetDpiForWindow/96 = 物理客户区坐标；
#   · 不调用 SetWindowPos 改尺寸/位置（R26），只 SetForegroundWindow + PrintWindow；
#   · 断言依据是 FUSION_STEP8_TRACE 的数值序列 + 截图（R45 只把截图当视觉证据）。
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class S8 {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT pt);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint attach, uint attachTo, bool value);
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr hWnd, int cmd);
    [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr hWnd);
}
"@
[S8]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
# 被测 GUI 进程只能写 exe 同目录（workspace 下其它目录对子进程是 ACCESS_DENIED），
# 所以 trace 先落在 build\Release，再由本脚本复制进 artifacts 作为证据。
$traceRaw = Join-Path (Split-Path -Parent $Exe) 'step8_trace.log'
$trace = Join-Path $OutDir 'trace.log'
$summaryPath = Join-Path $OutDir 'probe_summary.txt'
Remove-Item -LiteralPath $traceRaw -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $trace -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $summaryPath -Force -ErrorAction SilentlyContinue

Get-Process ui_step8_test -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(2000) | Out-Null }
Start-Sleep -Milliseconds 400

# R49：一律用 CreateProcess 直启（UseShellExecute=false），不走会触发
# Attachment Manager「未知发布者」确认框的 ShellExecute 路径。
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $Exe
$psi.WorkingDirectory = Split-Path -Parent $Exe
$psi.UseShellExecute = $false
$psi.EnvironmentVariables['FUSION_STEP8_TRACE'] = $traceRaw
$p = [System.Diagnostics.Process]::Start($psi)
if ($null -eq $p) { throw "CreateProcess failed: $Exe" }
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "ui_step8_test exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { $p.Kill(); throw 'no main window' }

# 前台门禁：Windows 不允许后台进程直接把窗口提到前台，必须短暂 AttachThreadInput
# 到当前前台线程（R6 的键盘/抓图前置条件）。失败就放弃截图，不抓别人的窗口。
function ForceForeground([IntPtr]$target) {
    if ([S8]::GetForegroundWindow() -eq $target) { return $true }
    $fg = [S8]::GetForegroundWindow()
    $fgPid = 0
    $fgThread = [S8]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [S8]::GetCurrentThreadId()
    [void][S8]::AttachThreadInput($myThread, $fgThread, $true)
    [void][S8]::ShowWindowAsync($target, 5)
    [void][S8]::BringWindowToTop($target)
    [void][S8]::SetForegroundWindow($target)
    [void][S8]::SetFocus($target)
    [void][S8]::AttachThreadInput($myThread, $fgThread, $false)
    Start-Sleep -Milliseconds 400
    return ([S8]::GetForegroundWindow() -eq $target)
}

[void](ForceForeground $hwnd)
Start-Sleep -Milliseconds $SettleMs
if (-not (ForceForeground $hwnd)) {
    $fg = [S8]::GetForegroundWindow()
    $p.Kill()
    throw "not foreground, refuse to capture/input (fg=$fg hwnd=$hwnd)"
}
# 把物理指针停到**窗口矩形之外**：桌面上的真实鼠标移动会混进同一个窗口过程，
# 拖拽断言会被污染。停靠点必须真的在窗口外，且只在没有按键按下时移动指针
# （拖拽中移动指针会被宿主当成"抬起丢了"而取消本次拖拽）。
$screenW = [S8]::GetSystemMetrics(0)
$screenH = [S8]::GetSystemMetrics(1)
$script:parkX = 0
$script:parkY = 0
$candidates = @(@(0, 0), @(($screenW - 2), 0), @(0, ($screenH - 2)), @(($screenW - 2), ($screenH - 2)))
foreach ($point in $candidates) {
    $inside = ($point[0] -ge $wr.Left -and $point[0] -le $wr.Right -and $point[1] -ge $wr.Top -and $point[1] -le $wr.Bottom)
    if (-not $inside) { $script:parkX = $point[0]; $script:parkY = $point[1]; break }
}
function Park { [S8]::SetCursorPos($script:parkX, $script:parkY) | Out-Null }
Park
Start-Sleep -Milliseconds 400

$wr = New-Object S8+RECT; [S8]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
$cr = New-Object S8+RECT; [S8]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$org = New-Object S8+POINT; [S8]::ClientToScreen($hwnd, [ref]$org) | Out-Null
$scale = [double]([S8]::GetDpiForWindow($hwnd)) / 96.0
$cw = $cr.Right - $cr.Left; $ch = $cr.Bottom - $cr.Top
$offX = $org.X - $wr.Left; $offY = $org.Y - $wr.Top
Write-Host "window=$($wr.Right - $wr.Left)x$($wr.Bottom - $wr.Top) client=${cw}x${ch} dpi=$scale offset=($offX,$offY)"
if ($cw -lt 400 -or $ch -lt 400) { throw "client rect suspicious: ${cw}x${ch}" }

$script:failures = New-Object System.Collections.Generic.List[string]
function Check([bool]$ok, [string]$what) {
    if ($ok) { Write-Host "PASS $what" } else { Write-Host "FAIL $what"; $script:failures.Add($what) | Out-Null }
}

function P([double]$lx, [double]$ly) {
    $x = [int][math]::Round($lx * $script:scale)
    $y = [int][math]::Round($ly * $script:scale)
    return [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
}
function DownLeft([double]$lx, [double]$ly) { [S8]::PostMessage($hwnd, 0x0201, [IntPtr]1, (P $lx $ly)) | Out-Null }
function UpLeft([double]$lx, [double]$ly) { [S8]::PostMessage($hwnd, 0x0202, [IntPtr]0, (P $lx $ly)) | Out-Null }
function DownRight([double]$lx, [double]$ly) { [S8]::PostMessage($hwnd, 0x0204, [IntPtr]2, (P $lx $ly)) | Out-Null }
function UpRight([double]$lx, [double]$ly) { [S8]::PostMessage($hwnd, 0x0205, [IntPtr]0, (P $lx $ly)) | Out-Null }
function MoveP([double]$lx, [double]$ly, [int]$buttons) { [S8]::PostMessage($hwnd, 0x0200, [IntPtr]$buttons, (P $lx $ly)) | Out-Null }

function Shot([string]$name) {
    $bmp = New-Object System.Drawing.Bitmap ($wr.Right - $wr.Left), ($wr.Bottom - $wr.Top)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    $ok = [S8]::PrintWindow($hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc); $g.Dispose()
    if (-not $ok) { $bmp.Dispose(); throw "PrintWindow failed: $name" }
    $crop = New-Object System.Drawing.Bitmap $cw, $ch
    $gc = [System.Drawing.Graphics]::FromImage($crop)
    $gc.DrawImage($bmp, (New-Object System.Drawing.Rectangle 0, 0, $cw, $ch), (New-Object System.Drawing.Rectangle $offX, $offY, $cw, $ch), [System.Drawing.GraphicsUnit]::Pixel)
    $gc.Dispose(); $bmp.Dispose()
    $file = Join-Path $OutDir "$name.png"
    $crop.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
    $crop.Dispose()
    Write-Host "shot=$file"
}

# ---------------- 8b：1 行 → 10 行 ----------------
Shot '8b_1line'
Park
DownLeft 130 578; Start-Sleep -Milliseconds 60; UpLeft 130 578
Start-Sleep -Milliseconds 900
DownLeft 360 578; Start-Sleep -Milliseconds 60; UpLeft 360 578
Start-Sleep -Milliseconds 700
Shot '8b_10line'

# ---------------- 8c：点击带 link 的 run ----------------
Park
DownLeft 500 86; Start-Sleep -Milliseconds 60; UpLeft 500 86
Start-Sleep -Milliseconds 800
Shot '8c_link_click'

# ---------------- 8d：重叠按钮 + BringToFront ----------------
Park
DownLeft 650 358; Start-Sleep -Milliseconds 60; UpLeft 650 358
Start-Sleep -Milliseconds 500
DownLeft 600 499; Start-Sleep -Milliseconds 60; UpLeft 600 499
Start-Sleep -Milliseconds 900
DownLeft 650 358; Start-Sleep -Milliseconds 60; UpLeft 650 358
Start-Sleep -Milliseconds 800
Shot '8d_zorder'

# ---------------- 8a：拖动中截图 + 移出控件仍收到 OnDrag ----------------
Park
Shot '8a_before'
DownLeft 60 100
Start-Sleep -Milliseconds 80
foreach ($pt in @(@(100,130), @(180,180), @(280,240), @(420,320))) {
    MoveP $pt[0] $pt[1] 1
    Start-Sleep -Milliseconds 120
}
Start-Sleep -Milliseconds 500
Shot '8a_drag_mid'
UpLeft 420 320
Start-Sleep -Milliseconds 500

# ---------------- 8a：Esc 取消 ----------------
Park
DownLeft 450 320
Start-Sleep -Milliseconds 80
MoveP 520 380 1
Start-Sleep -Milliseconds 250
[S8]::PostMessage($hwnd, 0x0100, [IntPtr]0x1B, [IntPtr]1) | Out-Null   # WM_KEYDOWN VK_ESCAPE
Start-Sleep -Milliseconds 350
UpLeft 520 380
Start-Sleep -Milliseconds 500
Shot '8a_esc_cancelled'

# ---------------- 8a：两个指针各自独立（左 = D，右 = C；专用目标） ----------------
Park
DownLeft 220 660
Start-Sleep -Milliseconds 80
MoveP 250 668 1
Start-Sleep -Milliseconds 150
DownRight 80 660
Start-Sleep -Milliseconds 80
MoveP 110 668 3          # MK_LBUTTON | MK_RBUTTON
Start-Sleep -Milliseconds 150
UpLeft 110 668
Start-Sleep -Milliseconds 150
MoveP 140 676 2          # 只剩右键指针
Start-Sleep -Milliseconds 150
UpRight 140 676
Start-Sleep -Milliseconds 700
Shot '8a_two_pointers'

# ---------------- 关闭 < 2s ----------------
$sw = [System.Diagnostics.Stopwatch]::StartNew()
[S8]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 40; $i++) {
    Start-Sleep -Milliseconds 50
    $p.Refresh()
    if ($p.HasExited) { $closed = $true; break }
}
$sw.Stop()
$closeMs = $sw.ElapsedMilliseconds
Check $closed "close.exited"
Check ($closeMs -lt 2000) "close.under2s ($closeMs ms)"
if (-not $closed) { $p.Kill() }
Start-Sleep -Milliseconds 300
if (Test-Path -LiteralPath $traceRaw) {
    Copy-Item -LiteralPath $traceRaw -Destination $trace -Force
}
if (Test-Path -LiteralPath $traceRaw) { Remove-Item -LiteralPath $traceRaw -Force -ErrorAction SilentlyContinue }

# ---------------- trace 断言 ----------------
$lines = @()
if (Test-Path -LiteralPath $trace) { $lines = Get-Content -LiteralPath $trace }
Check ($lines.Count -gt 0) 'trace.exists'
$all = $lines -join "`n"

# 8b：两条 sizehint 记录的 before/after 高度差
$sizeMatches = [regex]::Matches($all, 'sizehint: mode=(\S+) lines=(\d+) h=([0-9.]+)')
Check ($sizeMatches.Count -ge 2) "sizehint.records ($($sizeMatches.Count))"
$h1 = 0.0; $h10 = 0.0
foreach ($m in $sizeMatches) {
    if ($m.Groups[2].Value -eq '1') { $h1 = [double]$m.Groups[3].Value }
    if ($m.Groups[2].Value -eq '10') { $h10 = [double]$m.Groups[3].Value }
}
Check ($h1 -gt 0 -and $h10 -gt 0) "sizehint.heights ($h1 / $h10)"
Check (($h10 - $h1) -ge 100.0) "sizehint.10line_taller_by_>=100 ($([math]::Round($h10 - $h1, 1)) px)"

# 8b 另外两项：ImageFrame 按比例、TextInput 多行按行数
$mImage = [regex]::Match($all, 'sizehint: image ratio=4:3 width=200 h=([0-9.]+)')
Check ($mImage.Success -and [double]$mImage.Groups[1].Value -ge 149.0 -and [double]$mImage.Groups[1].Value -le 151.0) "sizehint.image_ratio ($($mImage.Groups[1].Value))"
$mInput = [regex]::Match($all, 'sizehint: textinput multiline lines=10 h=([0-9.]+)')
Check ($mInput.Success -and [double]$mInput.Groups[1].Value -ge 150.0) "sizehint.textinput_multiline ($($mInput.Groups[1].Value))"

# 8c：link 命中 + RunRect
$mLink = [regex]::Match($all, 'hit: link=doc://guide charOffset=(\d+)')
Check $mLink.Success 'richtext.link_clicked'
$mRun = [regex]::Match($all, 'hit: run=0 rect=\(([0-9.]+),([0-9.]+),([0-9.]+),([0-9.]+)\)')
Check $mRun.Success 'richtext.run_rect'
if ($mRun.Success) {
    $r = @([double]$mRun.Groups[1].Value, [double]$mRun.Groups[2].Value, [double]$mRun.Groups[3].Value, [double]$mRun.Groups[4].Value)
    Check (($r[0] -le 500 -and 500 -le $r[2]) -or ($r[0] -le 520 -and 520 -le $r[2])) "richtext.click_inside_run x=[$($r[0]),$($r[2])]"
}

# 8d：第一次点 above、BringToFront 后点 under
$clickAbove = $all.IndexOf('click: id=above')
$clickUnder = $all.IndexOf('click: id=under')
$zBring = $all.IndexOf('z: bring under')
Check ($clickAbove -ge 0) 'overlay.first_click_above'
Check ($zBring -ge 0) 'overlay.bring_called'
Check ($clickUnder -gt $zBring) 'overlay.after_bring_hit_under'

# 8a：拖动序列（A 是捕获者；client 已移出按下时的控件矩形）
$dragLines = @($lines | Where-Object { $_ -like 'drag: A:drag*' })
Check ($dragLines.Count -ge 3) "drag.A_drag_count ($($dragLines.Count))"
$outside = $false
foreach ($line in $dragLines) {
    $m = [regex]::Match($line, 'client=\(([0-9.]+),([0-9.]+)\)')
    if ($m.Success) {
        $x = [double]$m.Groups[1].Value; $y = [double]$m.Groups[2].Value
        if ($x -lt 30 -or $x -gt 250 -or $y -lt 80 -or $y -gt 160) { $outside = $true }
    }
}
Check $outside 'drag.received_outside_initial_bounds'
$escEnd = [regex]::Match($all, 'drag: A:end pointer=1 cancelled=1')
Check $escEnd.Success 'drag.esc_cancelled_end'

# 两个指针：D(pointer1) 先开始、结束；之后 C(pointer2) 仍在拖
$dStart = $all.IndexOf('drag: D:start pointer=1')
$cStartRight = $all.IndexOf('drag: C:start pointer=2')
$dEnd = $all.IndexOf('drag: D:end pointer=1')
$cDragAfterDEnd = $all.IndexOf('drag: C:drag pointer=2', [math]::Max($dEnd, 0))
Check ($dStart -ge 0 -and $cStartRight -gt $dStart) 'drag.two_pointers_started_independently'
Check ($dEnd -gt $cStartRight) 'drag.left_pointer_ended'
Check ($cDragAfterDEnd -gt $dEnd) 'drag.right_pointer_continues_after_left_end'

$summary = @()
$summary += "PASS=$($script:failures.Count -eq 0) FAILURES=$($script:failures.Count)"
$summary += "closeMs=$closeMs"
$summary += "sizehint.h1=$([math]::Round($h1, 2)) sizehint.h10=$([math]::Round($h10, 2)) delta=$([math]::Round($h10 - $h1, 2))"
if ($mImage.Success) { $summary += "sizehint.image=$($mImage.Groups[1].Value)" }
if ($mInput.Success) { $summary += "sizehint.textinput=$($mInput.Groups[1].Value)" }
$summary += "a.dragLines=$($dragLines.Count)"
if ($mRun.Success) { $summary += "richtext.runRect=$($mRun.Groups[1].Value),$($mRun.Groups[2].Value),$($mRun.Groups[3].Value),$($mRun.Groups[4].Value)" }
if ($script:failures.Count -gt 0) { $summary += "FAILED: " + ($script:failures -join '; ') }
$summary | Set-Content -LiteralPath $summaryPath -Encoding UTF8
Write-Host ($summary -join "`n")

if ($script:failures.Count -gt 0) { exit 1 }
exit 0