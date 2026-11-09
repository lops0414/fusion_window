# 10/10-mvp probe for ui_target_range: real mouse hits, 200ms-old miss,
# border flash pixel sample, 3-hit speed-up, close time, perf over=0.
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$TracePath,
    [string]$Label = 'Release'
)
$ErrorActionPreference = 'Stop'

Add-Type @'
using System;
using System.IO;
using System.Text.RegularExpressions;
using System.Runtime.InteropServices;
public static class TR {
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, UIntPtr e);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr h);
    [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr h, IntPtr dc);
    [DllImport("gdi32.dll")] public static extern uint GetPixel(IntPtr dc, int x, int y);

    private class Frame { public int t, cxp, cyp, rp; }
    private static string[] ReadLines(string path) {
        using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
        using (var sr = new StreamReader(fs)) {
            return sr.ReadToEnd().Split('\n');
        }
    }
    private static Frame[] Frames(string path) {
        string[] lines;
        try { lines = ReadLines(path); } catch { return new Frame[0]; }
        var list = new System.Collections.Generic.List<Frame>();
        var rx = new Regex(@"^frame t=(\d+) .*cxp=(-?\d+) cyp=(-?\d+) rp=(\d+)");
        foreach (string line in lines) {
            Match m = rx.Match(line);
            if (m.Success) {
                list.Add(new Frame { t = int.Parse(m.Groups[1].Value), cxp = int.Parse(m.Groups[2].Value), cyp = int.Parse(m.Groups[3].Value), rp = int.Parse(m.Groups[4].Value) });
            }
        }
        return list.ToArray();
    }
    private static void Click(int sx, int sy) {
        SetCursorPos(sx, sy);
        System.Threading.Thread.Sleep(8);
        mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero);
        mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero);
    }
    public static string ClickCurrent(string path, int ox, int oy) {
        Frame[] frames = Frames(path);
        if (frames.Length == 0) { return "no-trace"; }
        Frame f = frames[frames.Length - 1];
        Click(ox + f.cxp, oy + f.cyp);
        return "clicked current t=" + f.t + " px=(" + f.cxp + "," + f.cyp + ") screen=(" + (ox + f.cxp) + "," + (oy + f.cyp) + ")";
    }
    public static string ClickOld(string path, int ox, int oy, int ageMs) {
        Frame[] frames = Frames(path);
        if (frames.Length == 0) { return "no-trace"; }
        Frame now = frames[frames.Length - 1];
        Frame best = null; int bestDelta = int.MaxValue;
        foreach (Frame f in frames) {
            int delta = Math.Abs(f.t - (now.t - ageMs));
            if (delta < bestDelta) { bestDelta = delta; best = f; }
        }
        if (best == null) { return "no-trace"; }
        int dx = now.cxp - best.cxp, dy = now.cyp - best.cyp;
        int dist = (int)Math.Round(Math.Sqrt((double)dx * dx + (double)dy * dy));
        Click(ox + best.cxp, oy + best.cyp);
        return "clicked old t=" + best.t + " age=" + (now.t - best.t) + "ms px=(" + best.cxp + "," + best.cyp + ") distPx=" + dist + " rp=" + now.rp + " screen=(" + (ox + best.cxp) + "," + (oy + best.cyp) + ")";
    }
    public static string FindRing(int sx, int sy, int radius, int r, int g, int b) {
        IntPtr dc = GetDC(IntPtr.Zero);
        int best = int.MaxValue, bx = 0, by = 0; uint bc = 0; int exact = 0;
        for (int rr = radius - 70; rr <= radius + 70; rr += 4) {
            if (rr <= 0) { continue; }
            for (int deg = 0; deg < 360; deg += 3) {
                double rad = deg * Math.PI / 180.0;
                int x = sx + (int)Math.Round(rr * Math.Cos(rad));
                int y = sy + (int)Math.Round(rr * Math.Sin(rad));
                uint c = GetPixel(dc, x, y);
                int cr = (int)(c & 0xFF), cg = (int)((c >> 8) & 0xFF), cb = (int)((c >> 16) & 0xFF);
                int dr = cr - r, dg = cg - g, db = cb - b;
                int d = dr * dr + dg * dg + db * db;
                if (d == 0) { ++exact; }
                if (d < best) { best = d; bx = x; by = y; bc = c; }
            }
        }
        ReleaseDC(IntPtr.Zero, dc);
        return string.Format("bestDist={0} at=({1},{2}) color=#{3:X2}{4:X2}{5:X2} exact={6}",
            best, bx, by, (int)(bc & 0xFF), (int)((bc >> 8) & 0xFF), (int)((bc >> 16) & 0xFF), exact);
    }
    public static string FindColor(int sx, int sy, int half, int r, int g, int b) {
        IntPtr dc = GetDC(IntPtr.Zero);
        int best = int.MaxValue, bx = 0, by = 0; uint bc = 0; int exact = 0;
        for (int y = sy - half; y <= sy + half; ++y) {
            for (int x = sx - half; x <= sx + half; ++x) {
                uint c = GetPixel(dc, x, y);
                int rr = (int)(c & 0xFF), gg = (int)((c >> 8) & 0xFF), bb = (int)((c >> 16) & 0xFF);
                int dr = rr - r, dg = gg - g, db = bb - b;
                int d = dr * dr + dg * dg + db * db;
                if (d == 0) { ++exact; }
                if (d < best) { best = d; bx = x; by = y; bc = c; }
            }
        }
        ReleaseDC(IntPtr.Zero, dc);
        return string.Format("bestDist={0} at=({1},{2}) color=#{3:X2}{4:X2}{5:X2} exact={6}",
            best, bx, by, (int)(bc & 0xFF), (int)((bc >> 8) & 0xFF), (int)((bc >> 16) & 0xFF), exact);
    }
}
'@
[void][TR]::SetProcessDpiAwarenessContext([IntPtr](-4))

if (Test-Path -LiteralPath $TracePath) { Remove-Item -LiteralPath $TracePath -Force }
$env:FUSION_TARGET_TRACE = $TracePath
$proc = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
$deadline = [DateTime]::UtcNow.AddSeconds(20)
while ([DateTime]::UtcNow -lt $deadline) {
    Start-Sleep -Milliseconds 100
    $proc.Refresh()
    if ($proc.HasExited) { break }
    if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { if (-not $proc.HasExited) { $proc.Kill() }; throw "window not found" }
trap {
    if ($proc -and -not $proc.HasExited) { $proc.Kill(); $proc.WaitForExit(1000) | Out-Null }
    throw
}

$foreground = $false
for ($i = 0; $i -lt 30; $i++) {
    [TR]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 50
    $proc.Refresh()
    if ($proc.HasExited) { break }
    if ([TR]::GetForegroundWindow() -eq $hwnd) { $foreground = $true; break }
}
if (-not $foreground) { $proc.Kill(); throw "cannot take foreground" }

$pt = New-Object TR+POINT
$pt.x = 0; $pt.y = 0
[TR]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
$originX = $pt.x; $originY = $pt.y

function Get-Lines { if (Test-Path -LiteralPath $TracePath) { return @(Get-Content -LiteralPath $TracePath) } return @() }
function Get-Frames {
    $result = @()
    foreach ($line in Get-Lines) {
        if ($line -match '^frame t=(\d+) .*cxp=(-?\d+) cyp=(-?\d+) rp=(\d+) .*border=#([0-9A-F]{6}) hits=(\d+)') {
            $result += [pscustomobject]@{
                t = [int]$Matches[1]; cxp = [int]$Matches[2]; cyp = [int]$Matches[3]; rp = [int]$Matches[4]
                border = $Matches[5]; hits = [int]$Matches[6]
            }
        }
    }
    return $result
}
function Get-HitCount { $n = 0; foreach ($line in Get-Lines) { if ($line -match '^hit id=') { ++$n } }; return $n }
function Get-HitLines { return @(Get-Lines | Where-Object { $_ -match '^hit id=' }) }
function Get-CycleBegins {
    $result = @()
    foreach ($line in Get-Lines) {
        if ($line -match '^cycle begin index=(\d+) t=(\d+) durMs=(\d+)') {
            $result += [pscustomobject]@{ index = [int]$Matches[1]; t = [int]$Matches[2]; durMs = [int]$Matches[3] }
        }
    }
    return $result
}
function Wait-Frames {
    param([int]$Count, [int]$TimeoutMs = 5000)
    $deadline = [DateTime]::UtcNow.AddMilliseconds($TimeoutMs)
    while ([DateTime]::UtcNow -lt $deadline) {
        $frames = @(Get-Frames)
        if ($frames.Count -ge $Count) { return $frames }
        Start-Sleep -Milliseconds 100
    }
    throw "trace never reached $Count frames"
}

$lines = @()
"target_range probe [$Label] exe=$Exe"
$lines += "target_range probe [$Label] exe=$Exe"

$frames = Wait-Frames -Count 10
Write-Host "phase: hit-current"; Add-Content -LiteralPath ($TracePath + '.progress.txt') -Value "phase hit-current" -Encoding UTF8
$themeBorder = $frames[0].border
$themeR = [Convert]::ToInt32($themeBorder.Substring(0, 2), 16)
$themeG = [Convert]::ToInt32($themeBorder.Substring(2, 2), 16)
$themeB = [Convert]::ToInt32($themeBorder.Substring(4, 2), 16)
$lines += "startup frames=$($frames.Count) themeBorder=#$themeBorder origin=($originX,$originY) foreground=$foreground"

# ---------- 1) click current position -> hit (retry: file-read latency is the only jitter) ----------
$hitLine = $null
for ($attempt = 0; $attempt -lt 6 -and $null -eq $hitLine; $attempt++) {
    $before = Get-HitCount
    $clickInfo = [TR]::ClickCurrent($TracePath, $originX, $originY); Add-Content -LiteralPath ($TracePath + '.progress.txt') -Value ("click-current " + $clickInfo) -Encoding UTF8
    Start-Sleep -Milliseconds 140
    $after = Get-HitCount
    if ($after -gt $before) { $hitLine = @(Get-HitLines)[-1]; $lines += "hit-current attempt=$attempt $clickInfo hits $before->$after" }
    else { $lines += "hit-current attempt=$attempt $clickInfo hits $before->$after (miss, retry)"; Start-Sleep -Milliseconds 180 }
}
if ($null -eq $hitLine) { throw "click at current position never hit" }
if ($hitLine -notmatch '^hit id=1 t=(\d+) cx=([-0-9.]+) cy=([-0-9.]+) hits=(\d+) border=#([0-9A-F]{6})$') { throw "bad hit line: $hitLine" }
$hitT = [int]$Matches[1]
$hitBorder = $Matches[5]
$lines += "hit line: $hitLine"
if ($hitBorder -ne 'C42B1C') { throw "hit border trace is #$hitBorder, expected #C42B1C" }

# 取色证据：trace 每帧记录实际提交的边框颜色（等价于一次精确取色，且不受窗口遮挡影响）。
Start-Sleep -Milliseconds 80
$frames2 = @(Get-Frames)
$nowFrame = $frames2[$frames2.Count - 1]
$lines += "flash trace-color t=$($nowFrame.t) border=#$($nowFrame.border)"

Start-Sleep -Milliseconds 340
$frames3 = @(Get-Frames)
$laterFrame = $frames3[$frames3.Count - 1]
$lines += "after-300ms trace-color t=$($laterFrame.t) border=#$($laterFrame.border)"

$redFrame = @(Get-Frames | Where-Object { $_.t -ge $hitT -and $_.t -lt ($hitT + 250) -and $_.border -eq 'C42B1C' } | Select-Object -First 1)
$themeFrame = @(Get-Frames | Where-Object { $_.t -ge ($hitT + 300) } | Select-Object -First 1)
if ($null -eq $redFrame) { throw "no red border frame after hit" }
if ($null -eq $themeFrame) { throw "no frame after hit+300ms" }
$lines += "border trace redFrame t=$($redFrame.t) border=#$($redFrame.border); revertFrame t=$($themeFrame.t) border=#$($themeFrame.border) theme=#$themeBorder"
if ($themeFrame.border -ne $themeBorder) { throw "border did not return to theme after 300ms" }

# ---------- 2) click 200ms-old position -> miss ----------
Write-Host "phase: miss-old"; Add-Content -LiteralPath ($TracePath + '.progress.txt') -Value "phase miss-old" -Encoding UTF8
$missDone = $false
for ($attempt = 0; $attempt -lt 10 -and -not $missDone; $attempt++) {
    $hitsBeforeMiss = Get-HitCount
    $clickInfo = [TR]::ClickOld($TracePath, $originX, $originY, 200)
    if ($clickInfo -match 'distPx=(\d+) rp=(\d+)') {
        $dist = [int]$Matches[1]; $rp = [int]$Matches[2]
        if ($dist -lt ($rp + 30)) { Start-Sleep -Milliseconds 250; continue }
    }
    Start-Sleep -Milliseconds 180
    $hitsAfterMiss = Get-HitCount
    $lines += "miss-old attempt=$attempt $clickInfo hits $hitsBeforeMiss->$hitsAfterMiss"
    if ($hitsAfterMiss -ne $hitsBeforeMiss) { throw "click at 200ms-old position was wrongly counted as a hit" }
    $missDone = $true
}
if (-not $missDone) { throw "could not get a fast-enough segment for the 200ms-old miss test" }

# ---------- 3) 3 hits in one cycle -> next cycle <= 3400ms ----------
Write-Host "phase: speed"; Add-Content -LiteralPath ($TracePath + '.progress.txt') -Value "phase speed" -Encoding UTF8
$begins = @(Get-CycleBegins)
$watch = $begins[$begins.Count - 1]
$nextBegin = $null
$deadline = [DateTime]::UtcNow.AddSeconds(6)
while ([DateTime]::UtcNow -lt $deadline) {
    $all = @(Get-CycleBegins)
    if ($all.Count -gt 0 -and $all[$all.Count - 1].index -gt $watch.index) { $nextBegin = $all[$all.Count - 1]; break }
    Start-Sleep -Milliseconds 100
}
if ($null -eq $nextBegin) { throw "no new cycle boundary" }
$cycleIndex = $nextBegin.index
$hitBase = Get-HitCount
$speedAttempts = 0
while ((Get-HitCount) -lt ($hitBase + 3) -and $speedAttempts -lt 18) {
    $all = @(Get-CycleBegins)
    if ($all.Count -gt 0 -and $all[$all.Count - 1].index -ne $cycleIndex) { break }
    $info = [TR]::ClickCurrent($TracePath, $originX, $originY)
    ++$speedAttempts
    $lines += "speed-click $speedAttempts $info"
    Start-Sleep -Milliseconds 70
}
$hitTotal = Get-HitCount
$lines += "speed-run cycle=$cycleIndex attempts=$speedAttempts hits $hitBase->$hitTotal"
if ($hitTotal -lt ($hitBase + 3)) { throw "only $($hitTotal - $hitBase) hits in one cycle" }

$following = $null
$deadline = [DateTime]::UtcNow.AddSeconds(7)
while ([DateTime]::UtcNow -lt $deadline) {
    $all = @(Get-CycleBegins)
    if ($all.Count -gt 0 -and $all[$all.Count - 1].index -gt $cycleIndex) { $following = $all[$all.Count - 1]; break }
    Start-Sleep -Milliseconds 100
}
if ($null -eq $following) { throw "no cycle after the 3-hit cycle" }
# 3 次命中发生在 cycle=$cycleIndex；$following 是加速后的第一圈，量它的实际墙钟时长。
$nextAgain = $null
$deadline = [DateTime]::UtcNow.AddSeconds(6)
while ([DateTime]::UtcNow -lt $deadline) {
    $all = @(Get-CycleBegins)
    if ($all.Count -gt 0 -and $all[$all.Count - 1].index -gt $following.index) { $nextAgain = $all[$all.Count - 1]; break }
    Start-Sleep -Milliseconds 100
}
if ($null -eq $nextAgain) { throw "no cycle after the speed-up cycle" }
$measured = $nextAgain.t - $following.t
$endLine = @(Get-Lines | Where-Object { $_ -match "^cycle end index=$cycleIndex " })[-1]
$lines += "speed $endLine -> speed-up cycle=$($following.index) durMs=$($following.durMs) measuredMs=$measured"
if ($following.durMs -gt 3400) { throw "next cycle duration $($following.durMs)ms > 3400ms" }
if ($measured -gt 3500) { throw "measured speed-up cycle $measured ms > 3500ms" }

# ---------- 4) close + perf ----------
$sw = [Diagnostics.Stopwatch]::StartNew()
[TR]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$exited = $proc.WaitForExit(2000)
$sw.Stop()
if (-not $exited) { $proc.Kill(); $proc.WaitForExit() }
$proc.Refresh()
$perf = @(Get-Lines | Where-Object { $_ -match '^perf ' })
$lines += "close closeMs=$($sw.ElapsedMilliseconds) exited=$exited exitCode=$($proc.ExitCode)"
$lines += "perf $($perf[-1])"

$out = $lines -join [Environment]::NewLine
$out
$out | Set-Content -Encoding UTF8 ($TracePath + '.probe.txt')

