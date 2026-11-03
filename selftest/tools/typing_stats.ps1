# ============================================================================
# artifacts/selftest/typing_stats.ps1
# 纯静态统计：把当前工作树与 git HEAD 的测试脚本对比，估算
#   ① 固定睡眠（Get-DelayMs 表值）  ② 逐字符注入量（Send-Text 的字符合计）
#   ③ 由 ② 换算的逐字符睡眠成本（TextCharMs=22ms/字符）
# 不启动被测进程、不跑自测（R18）。用法：
#   powershell -NoProfile -ExecutionPolicy Bypass -File artifacts/selftest/typing_stats.ps1
# ============================================================================
[CmdletBinding()]
param([string]$Ref = 'HEAD')

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

function Read-Text([string]$path) { return [System.IO.File]::ReadAllText($path, [System.Text.Encoding]::UTF8) }

function Get-DelayMap([string]$text) {
    $map = @{}
    foreach ($m in [regex]::Matches($text, '(?m)^\s+(\w+Ms)\s*=\s*(\d+)')) { $map[$m.Groups[1].Value] = [int]$m.Groups[2].Value }
    return $map
}

function Split-Tests([string]$text) {
    $tests = [ordered]@{}
    $cur = $null
    foreach ($line in ($text -split "`r?`n")) {
        if ($line -match '^function\s+Invoke-Test(\w+)') { $cur = $matches[1]; $tests[$cur] = New-Object System.Collections.ArrayList }
        elseif ($cur) { [void]$tests[$cur].Add($line) }
    }
    return $tests
}

function Measure-Test($body, $delayMap, [int]$charMs) {
    $sleepMs = 0; $chars = 0; $bulk = 0
    foreach ($line in $body) {
        if ($line.TrimStart().StartsWith('#')) { continue }
        foreach ($m in [regex]::Matches($line, "Get-DelayMs\s+'(\w+)'")) {
            if ($delayMap.ContainsKey($m.Groups[1].Value)) { $sleepMs += $delayMap[$m.Groups[1].Value] }
        }
        foreach ($m in [regex]::Matches($line, "Send-Text(?:Bulk)?\s+'([^']*)'")) { $chars += $m.Groups[1].Length }
        if ($line -match 'Send-Text\s+\$[\w\[\]\.]+') { $chars += 40 }
        if ($line -match 'Send-TextBulk') { $bulk++ }
    }
    return [pscustomobject]@{ SleepMs = $sleepMs; Chars = $chars; TypeMs = ($chars * $charMs); Bulk = $bulk }
}

$oldText = (git -C $root show "${Ref}:artifacts/selftest/tests/NativeUi.Tests.ps1") -join "`n"
$oldCommon = (git -C $root show "${Ref}:artifacts/selftest/shared/Common.ps1") -join "`n"
$newText = Read-Text (Join-Path $PSScriptRoot '..\tests\NativeUi.Tests.ps1')
$newCommon = Read-Text (Join-Path $PSScriptRoot '..\shared\Common.ps1')

$oldDelays = Get-DelayMap $oldCommon
$newDelays = Get-DelayMap $newCommon
$charMs = if ($newDelays.ContainsKey('TextCharMs')) { $newDelays['TextCharMs'] } else { 22 }

$old = Split-Tests $oldText
$new = Split-Tests $newText

"对比基准: $Ref"
"逐字符延迟 TextCharMs = $charMs ms"
""
"{0,-28} {1,9} {2,9} {3,10} {4,10}" -f '测试', '旧睡眠ms', '新睡眠ms', '旧打字ms', '新打字ms'
$so = 0; $sn = 0; $to = 0; $tn = 0
foreach ($name in $old.Keys) {
    $o = Measure-Test $old[$name] $oldDelays $charMs
    $n = if ($new.Contains($name)) { Measure-Test $new[$name] $newDelays $charMs } else { [pscustomobject]@{ SleepMs = 0; Chars = 0; TypeMs = 0; Bulk = 0 } }
    $newType = if ($n.Bulk -gt 0) { 0 } else { $n.TypeMs }
    $so += $o.SleepMs; $sn += $n.SleepMs; $to += $o.TypeMs; $tn += $newType
    "{0,-28} {1,9} {2,9} {3,10} {4,10}" -f $name, $o.SleepMs, $n.SleepMs, $o.TypeMs, $newType
}
""
"合计固定睡眠: 旧 $so ms -> 新 $sn ms"
"合计逐字符:   旧 $to ms -> 新 $tn ms"
"估算总节省:   $($so + $to - $sn - $tn) ms"
""
"冗余注入检查:"
"  Send-Text `$multiLines: 旧=" + ([regex]::Matches($oldText, 'Send-Text \$multiLines').Count) + "  新=" + ([regex]::Matches($newText, 'Send-Text \$multiLines').Count)
"  Set-MultilineContentOnce: " + ([regex]::Matches($newText, 'Set-MultilineContentOnce').Count)
"  Send-TextBulk: " + ([regex]::Matches($newText, 'Send-TextBulk').Count)
"  Reset-InputContent: " + ([regex]::Matches($newText, 'Reset-InputContent').Count)
"  VK_DELETE: 旧=" + ([regex]::Matches($oldText, 'VK_DELETE').Count) + "  新=" + ([regex]::Matches($newText, 'VK_DELETE').Count)
