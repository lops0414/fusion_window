param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
    [string]$ShotDir = 'D:\contribute\fusion_window\artifacts\demo',
    [string]$Out = 'D:\contribute\fusion_window\artifacts\selftest\demo_regress.txt'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public class DR {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h,IntPtr hdc,uint f);
 [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
 [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
 [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
 [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
 [DllImport("user32.dll")] public static extern void mouse_event(uint f,int dx,int dy,uint d,IntPtr e);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern int GetSystemMetricsForDpi(int i,uint dpi);
 [DllImport("user32.dll")] public static extern bool AdjustWindowRectExForDpi(ref RECT r,uint style,bool menu,uint ex,uint dpi);
 [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h,StringBuilder sb,int n);
 [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h,int id);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb,IntPtr p);
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb,IntPtr p);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 public delegate bool EnumProc(IntPtr h, IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X,Y; }
}
"@
[void][DR]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $ShotDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path $Out) | Out-Null
$log = Join-Path $ShotDir 'demo_regress_log.txt'
Remove-Item -LiteralPath $log -ErrorAction SilentlyContinue
function Log([string]$text) { Add-Content -LiteralPath $log -Value $text -Encoding utf8 }

Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 250; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw 'demo exited before window created' }
    $found = [IntPtr]::Zero
    $cb = [DR+EnumProc]{ param($w,$x) [uint32]$q=0; [void][DR]::GetWindowThreadProcessId($w,[ref]$q); if ($q -eq $p.Id) { $sb=New-Object System.Text.StringBuilder 256; [void][DR]::GetClassName($w,$sb,256); if ($sb.ToString() -eq 'MainClass') { $script:found=$w; return $false } }; return $true }
    [void][DR]::EnumWindows($cb, [IntPtr]::Zero)
    if ($script:found -ne [IntPtr]::Zero) { $h = $script:found; break }
}
if ($h -eq [IntPtr]::Zero) { throw 'MainClass window not found' }
$fg = $false
for ($i = 0; $i -lt 30; $i++) {
    [void][DR]::SetForegroundWindow($h); Start-Sleep -Milliseconds 120
    if ([DR]::GetForegroundWindow() -eq $h) { $fg = $true; break }
}
Log "window=$h foreground=$fg"
Start-Sleep -Milliseconds 2000
$dpi = [DR]::GetDpiForWindow($h)
$capH = 56
$tmp = New-Object DR+RECT
[void][DR]::AdjustWindowRectExForDpi([ref]$tmp, 0x00CF0000, $false, 0, $dpi)
$capH = (-1 * $tmp.Top) - 2
function ClientOrigin { $oo = New-Object DR+POINT; [void][DR]::ClientToScreen($h, [ref]$oo); return $oo }
function HitTest([int]$sx, [int]$sy) {
    $lp = [IntPtr](($sy -shl 16) -bor ($sx -band 0xFFFF))
    return [DR]::SendMessage($h, 0x0084, [IntPtr]::Zero, $lp).ToInt64()
}
# 按 DWM 的 WM_NCHITTEST 真实返回值扫出三键区间（R14：不猜 SM_CXSIZE）
function ScanButtons {
    $o = ClientOrigin
    $cl = New-Object DR+RECT; [void][DR]::GetClientRect($h, [ref]$cl)
    $y = $o.Y + [int]($capH / 2)
    $runs = New-Object System.Collections.ArrayList
    $prev = -999; $runStart = 0
    for ($x = $cl.Right - 1; $x -ge [Math]::Max(0, $cl.Right - 500); $x--) {
        $ht = HitTest ($o.X + $x) $y
        if ($ht -ne $prev) {
            if ($prev -in 2,8,9,20,21,22) { [void]$runs.Add([pscustomobject]@{ht=$prev; left=$x+1; right=$runStart}) }
            $prev = $ht; $runStart = $x
        }
    }
    if ($prev -in 2,8,9,20,21,22) { [void]$runs.Add([pscustomobject]@{ht=$prev; left=0; right=$runStart}) }
    return $runs
}
function FindRun($runs, $codes) { return ($runs | Where-Object { $_.ht -in $codes } | Select-Object -First 1) }
function ClickClient([int]$cx, [int]$cy) {
    $oo = ClientOrigin
    [void][DR]::SetCursorPos(($oo.X + $cx), ($oo.Y + $cy))
    Start-Sleep -Milliseconds 120
    [DR]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 70
    [DR]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
}
function ClickRun($run) { ClickClient ([int](($run.left + $run.right)/2)) ([int]($capH/2)) }

$runs = ScanButtons
foreach ($r in $runs) { Log ("hitrun ht={0} x={1}..{2} w={3}" -f $r.ht, $r.left, $r.right, ($r.right-$r.left)) }
$closeRun = FindRun $runs @(2,20)
$maxRun = FindRun $runs @(9,22)
$minRun = FindRun $runs @(8,21)
$buttonsOk = ($closeRun -ne $null) -and ($maxRun -ne $null) -and ($minRun -ne $null)
Log "captionButtons close=$([bool]$closeRun) max=$([bool]$maxRun) min=$([bool]$minRun) capH=$capH dpi=$dpi"

# 1) 左栏原生面板：存在 + 可见 + 原生子控件可见可用 + 真实点击复选框切状态
$panel = [IntPtr]::Zero
$cb2 = [DR+EnumProc]{ param($w,$x) $sb=New-Object System.Text.StringBuilder 256; [void][DR]::GetClassName($w,$sb,256); if ($sb.ToString() -eq 'PanelClass') { $script:panel=$w; return $false }; return $true }
[void][DR]::EnumChildWindows($h, $cb2, [IntPtr]::Zero)
$panelVisible = ($panel -ne [IntPtr]::Zero) -and [DR]::IsWindowVisible($panel)
$controls = New-Object System.Collections.ArrayList
$cb3 = [DR+EnumProc]{ param($w,$x) if ([DR]::IsWindowVisible($w)) { [void]$controls.Add($w) }; return $true }
if ($panel -ne [IntPtr]::Zero) { [void][DR]::EnumChildWindows($panel, $cb3, [IntPtr]::Zero) }
$enabled = 0; foreach ($c in $controls) { if ([DR]::IsWindowEnabled($c)) { $enabled++ } }
Log ("panel=$panel visible={0} controls={1} enabled={2}" -f $panelVisible, $controls.Count, $enabled)
$checkInteractive = $false
$chk = [DR]::GetDlgItem($panel, 104)
if ($chk -ne [IntPtr]::Zero) {
    $before = [DR]::SendMessage($chk, 0x00F0, [IntPtr]::Zero, [IntPtr]::Zero).ToInt64()
    $cr = New-Object DR+RECT; [void][DR]::GetWindowRect($chk, [ref]$cr)
    [void][DR]::SetCursorPos([int](($cr.Left + $cr.Right)/2), [int](($cr.Top + $cr.Bottom)/2))
    Start-Sleep -Milliseconds 150
    [DR]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 70
    [DR]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
    Start-Sleep -Milliseconds 250
    $after = [DR]::SendMessage($chk, 0x00F0, [IntPtr]::Zero, [IntPtr]::Zero).ToInt64()
    $checkInteractive = ($before -ne $after)
    Log "checkbox before=$before after=$after toggled=$checkInteractive"
}
$leftPanel = ($panelVisible -and $controls.Count -ge 10 -and $enabled -ge 10 -and $checkInteractive)

# 2) 整窗截图（PrintWindow(2)）：左栏面板 + DWM 三键都在
$wr = New-Object DR+RECT; [void][DR]::GetClientRect($h, [ref]$wr)
$bmp = New-Object System.Drawing.Bitmap ($wr.Right-$wr.Left), ($wr.Bottom-$wr.Top)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc(); $shotOk = [DR]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
$shot = Join-Path $ShotDir 'demo_full.png'
$bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Log "screenshot=$shot ok=$shotOk size=$($wr.Right)x$($wr.Bottom)"

# 3) 最大化两次：False -> True -> False
$maxRestore = $false
if ($maxRun -ne $null) {
    $z0 = [DR]::IsZoomed($h)
    ClickRun $maxRun
    Start-Sleep -Milliseconds 900
    $z1 = [DR]::IsZoomed($h)
    $runs2 = ScanButtons
    $maxRun2 = FindRun $runs2 @(9,22)
    if ($maxRun2 -ne $null) {
        ClickRun $maxRun2
        Start-Sleep -Milliseconds 900
    }
    $z2 = [DR]::IsZoomed($h)
    $maxRestore = ($z0 -eq $false -and $z1 -eq $true -and $z2 -eq $false)
    Log "maximize z0=$z0 z1=$z1 z2=$z2 maxRestore=$maxRestore"
}

# 4) 最小化：IsIconic=True，再 SW_RESTORE 继续
$minimize = $false
if ($minRun -ne $null) {
    ClickRun $minRun
    Start-Sleep -Milliseconds 700
    $minimize = [DR]::IsIconic($h)
    Log "minimize iconic=$minimize"
    [void][DR]::ShowWindow($h, 9)
    Start-Sleep -Milliseconds 900
}

# 5) 关闭：真实点击关闭键，exit code 0 且 <2s
$runs3 = ScanButtons
$closeRun3 = FindRun $runs3 @(2,20)
if ($closeRun3 -eq $null) { $closeRun3 = $closeRun }
$t0 = [DateTime]::UtcNow
if ($closeRun3 -ne $null) { ClickRun $closeRun3 } else { [void][DR]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
$exited = $p.WaitForExit(2200)
$closeMs = [int]([DateTime]::UtcNow - $t0).TotalMilliseconds
$closeCode = 1
if ($exited) { $p.Refresh(); $closeCode = $p.ExitCode } else { $p.Kill() }
Log "close exited=$exited exitCode=$closeCode elapsedMs=$closeMs"

$pass = $leftPanel -and $buttonsOk -and $maxRestore -and $minimize -and ($closeCode -eq 0) -and ($closeMs -lt 2000)
$line = "demo leftPanel={0} dwmButtons={1} maxRestore={2} minimize={3} close={4} pass={5}" -f
    ([int]$leftPanel), ([int]$buttonsOk), ([int]$maxRestore), ([int]$minimize), $closeCode, ([int]$pass)
$line | Set-Content -LiteralPath $Out -Encoding utf8
Log $line
Write-Output $line
if (-not $pass) { exit 1 }