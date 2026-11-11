# 10b R15 + border + per-target speed probe for ui_target_range (8 targets, Lissajous).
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
public static class TR15 {
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, UIntPtr e);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);

    private class Frame { public int t, cxp, cyp, rp; }
    private static string[] ReadLines(string path) {
        using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
        using (var sr = new StreamReader(fs)) { return sr.ReadToEnd().Split('\n'); }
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
        SetCursorPos(sx, sy); System.Threading.Thread.Sleep(8);
        mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero);
        mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero);
    }
    public static string ClickCurrent(string path, int ox, int oy) {
        Frame[] frames = Frames(path);
        if (frames.Length == 0) { return "no-trace"; }
        Frame f = frames[frames.Length - 1];
        Click(ox + f.cxp, oy + f.cyp);
        return "clicked current t=" + f.t + " px=(" + f.cxp + "," + f.cyp + ")";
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
        return "clicked old t=" + best.t + " age=" + (now.t - best.t) + "ms px=(" + best.cxp + "," + best.cyp + ") distPx=" + dist + " rp=" + now.rp;
    }
}
'@
[void][TR15]::SetProcessDpiAwarenessContext([IntPtr](-4))

if (Test-Path -LiteralPath $TracePath) { Remove-Item -LiteralPath $TracePath -Force }
$env:FUSION_TARGET_TRACE = $TracePath
$env:FUSION_TARGET_COUNT = '8'
$env:FUSION_TARGET_TRAJECTORY = 'Lissajous'
$env:FUSION_TARGET_TRACE_FRAME_LINES = '1'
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
trap { if ($proc -and -not $proc.HasExited) { $proc.Kill() } ; Write-Host ("probe error: " + $_); throw }
$foreground = $false
for ($i = 0; $i -lt 30; $i++) {
    [TR15]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 50
    $proc.Refresh()
    if ($proc.HasExited) { break }
    if ([TR15]::GetForegroundWindow() -eq $hwnd) { $foreground = $true; break }
}
if (-not $foreground) { $proc.Kill(); throw "cannot take foreground" }

$pt = New-Object TR15+POINT
$pt.x = 0; $pt.y = 0
[TR15]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
$originX = $pt.x; $originY = $pt.y

function Get-Lines { if (Test-Path -LiteralPath $TracePath) { return @(Get-Content -LiteralPath $TracePath) } return @() }
function Get-Frames {
    $result = @()
    foreach ($line in Get-Lines) {
        if ($line -match '^frame t=(\d+) .*cxp=(-?\d+) cyp=(-?\d+) rp=(\d+).*border=#([0-9A-F]{6}) hits=(\d+)') {
            $result += [pscustomobject]@{ t = [int]$Matches[1]; cxp = [int]$Matches[2]; cyp = [int]$Matches[3]; rp = [int]$Matches[4]; border = $Matches[5]; hits = [int]$Matches[6] }
        }
    }
    return $result
}
function Get-HitLines { return @(Get-Lines | Where-Object { $_ -match '^hit id=' }) }
function Get-HitCount { return @(Get-HitLines).Count }
function Get-CycleBegins {
    $result = @()
    foreach ($line in Get-Lines) {
        if ($line -match '^cycle begin id=0 .*durMs=(\d+)') { $result += [int]$Matches[1] }
    }
    return $result
}
function Wait-Frames {
    param([int]$Count, [int]$TimeoutMs = 6000)
    $deadline = [DateTime]::UtcNow.AddMilliseconds($TimeoutMs)
    while ([DateTime]::UtcNow -lt $deadline) {
        $frames = @(Get-Frames)
        if ($frames.Count -ge $Count) { return $frames }
        Start-Sleep -Milliseconds 80
    }
    throw "trace never reached $Count frames"
}

$out = @()
$frames = Wait-Frames -Count 20
$theme = $frames[0].border
$out += "r15 probe [$Label] foreground=$foreground theme=#$theme origin=($originX,$originY)"

# 1) current position -> hit (id=0) and border #C42B1C -> theme in 300ms
$hitLine = $null
for ($attempt = 0; $attempt -lt 8 -and $null -eq $hitLine; $attempt++) {
    $before = Get-HitCount
    $info = [TR15]::ClickCurrent($TracePath, $originX, $originY)
    Start-Sleep -Milliseconds 140
    $after = Get-HitCount
    if ($after -gt $before) { $hitLine = @(Get-HitLines)[-1]; $out += "hit-current attempt=$attempt $info hits $before->$after" }
    else { $out += "hit-current attempt=$attempt $info hits $before->$after (miss retry)"; Start-Sleep -Milliseconds 120 }
}
if ($null -eq $hitLine) { throw "current-position click never hit" }
if ($hitLine -notmatch '^hit id=(\d+) t=(\d+) cx=([-0-9.]+) cy=([-0-9.]+) .*border=#([0-9A-F]{6})$') { throw "bad hit line: $hitLine" }
$hitId = [int]$Matches[1]; $hitT = [int]$Matches[2]
$out += "hit line: $hitLine"
if ($hitId -ne 0) { throw "expected id=0 hit, got $hitId" }
Start-Sleep -Milliseconds 80
$red = @(Get-Frames | Where-Object { $_.t -ge $hitT -and $_.t -lt ($hitT + 250) -and $_.border -eq 'C42B1C' } | Select-Object -First 1)
Start-Sleep -Milliseconds 320
$revert = @(Get-Frames | Where-Object { $_.t -ge ($hitT + 300) } | Select-Object -First 1)
if ($null -eq $red) { throw "no red border frame" }
if ($null -eq $revert) { throw "no frame after +300ms" }
$out += "border red t=$($red.t) #$($red.border); +$($revert.t - $hitT)ms t=$($revert.t) #$($revert.border) theme=#$theme"
if ($revert.border -ne $theme) { throw "border did not return to theme" }

# 2) 200ms-old position -> miss
$missDone = $false
for ($attempt = 0; $attempt -lt 10 -and -not $missDone; $attempt++) {
    $before = Get-HitCount
    $info = [TR15]::ClickOld($TracePath, $originX, $originY, 200)
    if ($info -match 'distPx=(\d+) rp=(\d+)') {
        $dist = [int]$Matches[1]; $rp = [int]$Matches[2]
        if ($dist -lt ($rp + 30)) { Start-Sleep -Milliseconds 250; continue }
    }
    Start-Sleep -Milliseconds 180
    $after = Get-HitCount
    $out += "miss-old attempt=$attempt $info hits $before->$after"
    if ($after -ne $before) { throw "200ms-old click wrongly hit" }
    $missDone = $true
}
if (-not $missDone) { throw "no fast segment for miss test" }

# 3) 3 hits in one target-0 cycle -> next cycle durMs <= 3400 (per-target speed)
$beginCount = @(Get-CycleBegins).Count
$baseHits = Get-HitCount
$attempts = 0
while ((Get-HitCount) -lt ($baseHits + 3) -and $attempts -lt 20) {
    [void][TR15]::ClickCurrent($TracePath, $originX, $originY)
    ++$attempts
    Start-Sleep -Milliseconds 70
}
$out += "speed-run attempts=$attempts hits $baseHits->$(Get-HitCount)"
$cycleEnd = $null
$deadline = [DateTime]::UtcNow.AddSeconds(7)
while ([DateTime]::UtcNow -lt $deadline) {
    $lines2 = @(Get-Lines | Where-Object { $_ -match '^cycle end id=0 ' })
    foreach ($candidate in $lines2) {
        if ($candidate -match 'hitsInCycle=(\d+)' -and [int]$Matches[1] -ge 3) { $cycleEnd = $candidate; break }
    }
    if ($null -ne $cycleEnd) { break }
    Start-Sleep -Milliseconds 120
}
if ($null -eq $cycleEnd) { throw "no cycle end with 3 hits" }
if ($cycleEnd -notmatch 'hitsInCycle=(\d+) nextDurMs=(\d+)') { throw "bad cycle end line: $cycleEnd" }
$hitsInCycle = [int]$Matches[1]; $nextDur = [int]$Matches[2]
$out += "cycle end: $cycleEnd"
if ($hitsInCycle -lt 3) { throw "only $hitsInCycle hits in the cycle" }
if ($nextDur -gt 3400) { throw "next cycle $nextDur ms > 3400" }

$sw = [Diagnostics.Stopwatch]::StartNew()
[TR15]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$exited = $proc.WaitForExit(2000)
$sw.Stop()
if (-not $exited) { $proc.Kill(); $proc.WaitForExit() }
$proc.Refresh()
$perf = @(Get-Lines | Where-Object { $_ -match '^perf ' })[-1]
$out += "close closeMs=$($sw.ElapsedMilliseconds) exited=$exited exitCode=$($proc.ExitCode)"
$out += "perf $perf"
$out -join [Environment]::NewLine
