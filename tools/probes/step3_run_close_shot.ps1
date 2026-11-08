param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$Screenshot = '',
    [int]$Page = -1,
    [switch]$HitTest,
    [int]$WindowTimeoutSec = 60,
    [int]$SettleMs = 1200,
    [int]$ExitTimeoutMs = 8000
)
$ErrorActionPreference = 'Stop'

Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Step3Win {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool attach);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT rect);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT rect);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT pt);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr wParam, IntPtr lParam);
  [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT value, int size);
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr context);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr wParam, IntPtr lParam);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessageTimeout(IntPtr h, uint msg, IntPtr wParam, IntPtr lParam, uint flags, uint timeout, out IntPtr result);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
}
"@
Add-Type -AssemblyName System.Drawing
# 与 R26 的提醒一致：脚本默认不感知 DPI，GetWindowRect/CopyFromScreen 会各走一套虚拟化坐标。
[Step3Win]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

if (-not (Test-Path -LiteralPath $Exe)) { throw "exe 不存在: $Exe" }
$exeName = [System.IO.Path]::GetFileNameWithoutExtension($Exe)

# 只清理同名且确实来自本仓库 build 目录的残留进程，不碰别人的同名程序。
Get-Process -Name $exeName -ErrorAction SilentlyContinue | ForEach-Object {
    try {
        if ($_.Path -and ($_.Path -ieq $Exe)) { $_.Kill(); $_.WaitForExit(3000) | Out-Null }
    } catch { }
}
Start-Sleep -Milliseconds 300

$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
$deadline = (Get-Date).AddSeconds($WindowTimeoutSec)
while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 200
    $p.Refresh()
    if ($p.HasExited) { throw "$exeName 提前退出，exit=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) {
    $p.Kill(); $p.WaitForExit(3000) | Out-Null
    throw "$exeName 在 ${WindowTimeoutSec}s 内没有出现主窗口"
}
Write-Output "hwnd=$hwnd pid=$($p.Id) title=$($p.MainWindowTitle)"

# 窗口对象在 onCreated 之前就存在，但 demo 的 onCreated 很重（建原生面板、D3D/ImGui）。
# 先等窗口线程能回 WM_NULL 再去抢前台，否则 SetForegroundWindow 在窗口忙时会被拒。
$responsive = $false
for ($i = 0; $i -lt 200; $i++) {
    [IntPtr]$probe = [IntPtr]::Zero
    $ok = [Step3Win]::SendMessageTimeout($hwnd, 0, [IntPtr]::Zero, [IntPtr]::Zero, 2, 100, [ref]$probe)
    if ($ok -ne [IntPtr]::Zero) { $responsive = $true; break }
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "$exeName 在等待可响应时退出，exit=$($p.ExitCode)" }
}
Write-Output "responsive=$responsive"

# R26：只允许 SetForegroundWindow；抢不到前台就放弃截图，不抓别的窗口。
$fg = $false
for ($i = 0; $i -lt 150; $i++) {
    [Step3Win]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([Step3Win]::GetForegroundWindow() -eq $hwnd) { $fg = $true; break }
    $fgHwnd = [Step3Win]::GetForegroundWindow()
    if ($fgHwnd -ne [IntPtr]::Zero) {
        [uint32]$fgPid = 0
        $fgThread = [Step3Win]::GetWindowThreadProcessId($fgHwnd, [ref]$fgPid)
        $self = [Step3Win]::GetCurrentThreadId()
        if ($fgThread -ne 0 -and $fgThread -ne $self) {
            [Step3Win]::AttachThreadInput($self, $fgThread, $true) | Out-Null
            [Step3Win]::SetForegroundWindow($hwnd) | Out-Null
            [Step3Win]::AttachThreadInput($self, $fgThread, $false) | Out-Null
            Start-Sleep -Milliseconds 150
            if ([Step3Win]::GetForegroundWindow() -eq $hwnd) { $fg = $true; break }
        }
    }
}
Write-Output "foreground=$fg"
Start-Sleep -Milliseconds $SettleMs

# 可选：切页（gallery 的 hooks.onMessage 处理 WM_APP+0x70；只做输入，不改窗口几何）。
if ($Page -ge 0) {
    [Step3Win]::PostMessage($hwnd, 0x8070, [IntPtr]$Page, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 700
    Write-Output "page=$Page"
}

$shotError = ''
if ($HitTest) {
    [Step3Win+RECT]$clientRect = New-Object Step3Win+RECT
    [Step3Win]::GetClientRect($hwnd, [ref]$clientRect) | Out-Null
    $cw = $clientRect.Right - $clientRect.Left
    $ch = $clientRect.Bottom - $clientRect.Top
    [Step3Win+POINT]$origin = New-Object Step3Win+POINT
    [Step3Win]::ClientToScreen($hwnd, [ref]$origin) | Out-Null
    $hit = {
        param([int]$x, [int]$y)
        $lp = [IntPtr](((($origin.Y + $y) -band 0xFFFF) -shl 16) -bor ((($origin.X + $x) -band 0xFFFF)))
        return [Step3Win]::SendMessage($hwnd, 0x84, [IntPtr]::Zero, $lp).ToInt64()
    }
    # WM_NCHITTEST 返回值：HTCLOSE=20 HTMAXBUTTON=9 HTCAPTION=2 HTLEFT=10 HTCLIENT=1
    Write-Output ("hittest close={0} caption={1} left={2} client={3}" -f (& $hit ($cw - 40) 20), (& $hit ([int]($cw / 2)) 20), (& $hit 3 ([int]($ch / 2))), (& $hit ([int]($cw / 2)) ([int]($ch / 2))))
}

if ($Screenshot -ne '') {
    if (-not $fg) {
        $shotError = '窗口没能到前台，按 R26 放弃截图（不抓其它窗口）'
    }
    elseif ([Step3Win]::GetForegroundWindow() -ne $hwnd) {
        $shotError = '截图前窗口已失去前台，放弃截图'
    }
    else {
        [Step3Win+RECT]$rect = New-Object Step3Win+RECT
        # 可见边界：GetWindowRect 含 Win11 的透明缩放边框（截出来会带进别的窗口）。
        $dwmHr = [Step3Win]::DwmGetWindowAttribute($hwnd, 9, [ref]$rect, [System.Runtime.InteropServices.Marshal]::SizeOf([type][Step3Win+RECT]))
        if ($dwmHr -ne 0) { [Step3Win]::GetWindowRect($hwnd, [ref]$rect) | Out-Null }
        $w = $rect.Right - $rect.Left
        $h = $rect.Bottom - $rect.Top
        if ($w -le 0 -or $h -le 0) { throw "窗口矩形非法: ${w}x${h}" }
        $dir = Split-Path -Parent $Screenshot
        if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
        $bmp = New-Object System.Drawing.Bitmap($w, $h)
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($rect.Left, $rect.Top, 0, 0, (New-Object System.Drawing.Size($w, $h)))
        $g.Dispose()
        $bmp.Save($Screenshot, [System.Drawing.Imaging.ImageFormat]::Png)
        $bmp.Dispose()
        Write-Output "screenshot=$Screenshot rect=($($rect.Left),$($rect.Top),${w},${h})"
    }
}

# 关闭路径：只 PostMessage(WM_CLOSE)，不用 Kill 掩盖挂起。
$sw = [System.Diagnostics.Stopwatch]::StartNew()
[Step3Win]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$exited = $p.WaitForExit($ExitTimeoutMs)
$sw.Stop()
$exitMs = $sw.ElapsedMilliseconds
if (-not $exited) {
    $p.Kill(); $p.WaitForExit(3000) | Out-Null
    Write-Output "wm_close exitMs=$exitMs hung=True (>${ExitTimeoutMs}ms)"
    exit 2
}
Write-Output "wm_close exitMs=$exitMs hung=False exitCode=$($p.ExitCode)"
if ($shotError -ne '') { throw $shotError }