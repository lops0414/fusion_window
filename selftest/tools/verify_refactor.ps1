# ============================================================================
# artifacts/selftest/verify_refactor.ps1
# 纯静态验证：解析三个脚本、语句多重集比对、结果键顺序、截图顺序、-ListTests 干跑。
# 不加载 Common、不启动被测进程、不发送任何输入，满足 R18。
# ============================================================================
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Entry = Join-Path $PSScriptRoot '..\..\selftest_native_ui.ps1'
$Entry = [System.IO.Path]::GetFullPath($Entry)
$CommonPath = Join-Path $PSScriptRoot '..\shared\Common.ps1'
$TestsPath = Join-Path $PSScriptRoot '..\tests\NativeUi.Tests.ps1'

function Read-Utf8Lines([string]$Path) {
    return [System.IO.File]::ReadAllText($Path, [System.Text.Encoding]::UTF8) -split "`r?`n"
}

function Read-OriginalLines {
    $tmp = Join-Path $env:TEMP 'selftest_native_ui.head.ps1'
    Push-Location $Root
    try {
        cmd /c "git show HEAD:artifacts/selftest_native_ui.ps1 > `"$tmp`"" | Out-Null
        if ($LASTEXITCODE -ne 0) {
            throw "git show failed: $LASTEXITCODE"
        }
    }
    finally {
        Pop-Location
    }
    $lines = [System.IO.File]::ReadAllText($tmp, [System.Text.Encoding]::UTF8) -split "`r?`n"
    Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue
    return $lines
}

function Get-SectionMap([string[]]$Lines, [string]$StartPattern) {
    $map = @{}
    $inside = $false
    foreach ($line in $Lines) {
        if (-not $inside) {
            if ($line -match $StartPattern) { $inside = $true }
            continue
        }
        if ($line -match '^\s*\}') { break }
        if ($line -match '^\s*([A-Za-z0-9_]+)\s*=\s*(\d+)\b') {
            $map[$matches[1]] = [int]$matches[2]
        }
    }
    return $map
}

function Get-NormalizedLines([string[]]$Lines, [hashtable]$Delays, [hashtable]$Timeouts) {
    $result = New-Object System.Collections.Generic.List[string]
    foreach ($raw in $Lines) {
        $line = $raw.Trim()
        if ([string]::IsNullOrWhiteSpace($line)) { continue }
        if ($line.StartsWith('#') -or $line.StartsWith('<#') -or $line.StartsWith('#>')) { continue }

        foreach ($key in $Delays.Keys) {
            $value = [string]$Delays[$key]
            $line = $line.Replace("(Get-DelayMs '$key')", $value)
            $line = $line.Replace("(Get-DelayMs `"$key`")", $value)
            $line = $line.Replace("`$script:Delays.$key", $value)
        }
        foreach ($key in $Timeouts.Keys) {
            $value = [string]$Timeouts[$key]
            $line = $line.Replace("(Get-ScaledMs `$script:Timeouts.$key)", $value)
            $line = $line.Replace("`$script:Timeouts.$key", $value)
        }
        $line = $line.Replace('Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)', 'Start-Sleep -Milliseconds $delayMs')
        $line = $line.Replace('Start-Sleep -Milliseconds (Get-ScaledMs $DelayMs)', 'Start-Sleep -Milliseconds $DelayMs')
        $line = $line.Replace('$script:', '$')
        $result.Add($line.ToLowerInvariant())
    }
    return $result.ToArray()
}

function Get-Multiset([string[]]$Lines) {
    $counts = @{}
    foreach ($line in $Lines) {
        if ($counts.ContainsKey($line)) { $counts[$line]++ } else { $counts[$line] = 1 }
    }
    return $counts
}

$commonLines = Read-Utf8Lines $CommonPath
$testsLines = Read-Utf8Lines $TestsPath
$entryLines = Read-Utf8Lines $Entry
$origLines = Read-OriginalLines

$delays = Get-SectionMap $commonLines '^\s*\$script:Delays\s*=\s*\[ordered\]@\{'
$timeouts = Get-SectionMap $commonLines '^\s*\$script:Timeouts\s*=\s*\[ordered\]@\{'

$parseOk = $true
Write-Output '=== 1) Parser ==='
foreach ($path in @($CommonPath, $TestsPath, $Entry)) {
    $tokens = $null
    $errors = $null
    [System.Management.Automation.Language.Parser]::ParseFile($path, [ref]$tokens, [ref]$errors) | Out-Null
    Write-Output ('{0} errs={1}' -f (Split-Path $path -Leaf), $errors.Count)
    if ($errors.Count -gt 0) {
        $parseOk = $false
        foreach ($parseError in $errors) {
            Write-Output ('  {0} @ {1}' -f $parseError.Message, $parseError.Extent)
        }
    }
}

Write-Output ''
Write-Output '=== 2) 语句多重集（去掉空行/纯注释，延迟与超时归一化）==='
$origNorm = Get-NormalizedLines $origLines $delays $timeouts
$newNorm = @()
$newNorm += Get-NormalizedLines $commonLines $delays $timeouts
$newNorm += Get-NormalizedLines $testsLines $delays $timeouts
$newNorm += Get-NormalizedLines $entryLines $delays $timeouts
$origCounts = Get-Multiset $origNorm
$newCounts = Get-Multiset $newNorm

$missing = New-Object System.Collections.Generic.List[object]
foreach ($key in $origCounts.Keys) {
    $newCount = 0
    if ($newCounts.ContainsKey($key)) { $newCount = $newCounts[$key] }
    if ($newCount -lt $origCounts[$key]) {
        $missing.Add([pscustomobject]@{
            Line = $key
            Missing = $origCounts[$key] - $newCount
        })
    }
}
Write-Output ('原语句={0} 新语句={1} 原有新无={2} 类 / {3} 行' -f `
    $origNorm.Count, $newNorm.Count, $missing.Count, (($missing | Measure-Object -Property Missing -Sum).Sum))
foreach ($item in ($missing | Sort-Object @{Expression='Missing';Descending=$true}, @{Expression='Line';Descending=$false})) {
    Write-Output ('{0,2}x | {1}' -f $item.Missing, $item.Line)
}

Write-Output ''
Write-Output '=== 3) 结果键顺序 ==='
$origResultStart = -1
for ($i = 0; $i -lt $origLines.Count; $i++) {
    if ($origLines[$i] -match '^\s*\$result\s*=\s*\[pscustomobject\]@\{') {
        $origResultStart = $i
        break
    }
}
$origKeys = New-Object System.Collections.Generic.List[string]
if ($origResultStart -ge 0) {
    for ($i = $origResultStart + 1; $i -lt $origLines.Count; $i++) {
        if ($origLines[$i] -match '^\s*\}') { break }
        if ($origLines[$i] -match '^\s*([A-Za-z_][A-Za-z0-9_]*)\s*=') {
            $origKeys.Add($matches[1])
        }
    }
}
$newKeyStart = -1
for ($i = 0; $i -lt $commonLines.Count; $i++) {
    if ($commonLines[$i] -match '^\s*\$script:ResultKeys\s*=\s*@\(') {
        $newKeyStart = $i
        break
    }
}
$newKeys = New-Object System.Collections.Generic.List[string]
if ($newKeyStart -ge 0) {
    for ($i = $newKeyStart + 1; $i -lt $commonLines.Count; $i++) {
        if ($commonLines[$i] -match '^\s*\)') { break }
        if ($commonLines[$i] -match "^\s*'([^']+)'") {
            $newKeys.Add($matches[1])
        }
    }
}
$keysSame = (($origKeys.Count -eq $newKeys.Count) -and (@(Compare-Object $origKeys $newKeys -SyncWindow 0).Count -eq 0))
Write-Output ('原键={0} 新键={1} 键名与顺序一致={2}' -f $origKeys.Count, $newKeys.Count, $keysSame)
if (-not $keysSame) {
    for ($i = 0; $i -lt [Math]::Max($origKeys.Count, $newKeys.Count); $i++) {
        $a = if ($i -lt $origKeys.Count) { $origKeys[$i] } else { '<none>' }
        $b = if ($i -lt $newKeys.Count) { $newKeys[$i] } else { '<none>' }
        if ($a -ne $b) { Write-Output ('  [{0}] {1} | {2}' -f $i, $a, $b) }
    }
}

Write-Output ''
Write-Output '=== 4) 截图顺序 ==='
$origShots = New-Object System.Collections.Generic.List[string]
foreach ($line in $origLines) {
    if ($line -match "Save-Capture\s+'([^']+)'") { $origShots.Add($matches[1]) }
}
$newShots = New-Object System.Collections.Generic.List[string]
foreach ($line in $testsLines) {
    if ($line -match "Save-Capture\s+'([^']+)'") { $newShots.Add($matches[1]) }
}
$shotsSame = (($origShots.Count -eq $newShots.Count) -and (@(Compare-Object $origShots $newShots -SyncWindow 0).Count -eq 0))
Write-Output ('原截图={0} 新截图={1} 顺序一致={2}' -f $origShots.Count, $newShots.Count, $shotsSame)
if (-not $shotsSame) {
    for ($i = 0; $i -lt [Math]::Max($origShots.Count, $newShots.Count); $i++) {
        $a = if ($i -lt $origShots.Count) { $origShots[$i] } else { '<none>' }
        $b = if ($i -lt $newShots.Count) { $newShots[$i] } else { '<none>' }
        if ($a -ne $b) { Write-Output ('  [{0}] {1} | {2}' -f $i, $a, $b) }
    }
}

Write-Output ''
Write-Output '=== 5) 注册表函数顺序 ==='
$funcNames = New-Object System.Collections.Generic.List[string]
foreach ($line in $testsLines) {
    if ($line -match '^function Invoke-Test([A-Za-z0-9_]+)') {
        $funcNames.Add($matches[1])
    }
}
$regNames = New-Object System.Collections.Generic.List[string]
foreach ($line in $testsLines) {
    if ($line -match "Name\s*=\s*'([^']+)'") {
        $regNames.Add($matches[1])
    }
}
$regSame = (($funcNames.Count -eq $regNames.Count) -and (@(Compare-Object $funcNames $regNames -SyncWindow 0).Count -eq 0))
Write-Output ('函数={0} 注册={1} 顺序一致={2}' -f $funcNames.Count, $regNames.Count, $regSame)

Write-Output ''
Write-Output '=== 6) 延迟 / 超时统计 ==='
$delayKeys = @($delays.Keys | Sort-Object)
Write-Output ('Delays键={0} Timeouts键={1}' -f $delays.Count, $timeouts.Count)
Write-Output ('Delays: ' + (($delayKeys | ForEach-Object { '{0}={1}' -f $_, $delays[$_] }) -join ', '))
Write-Output ('Timeouts: ' + ((@($timeouts.Keys | Sort-Object) | ForEach-Object { '{0}={1}' -f $_, $timeouts[$_] }) -join ', '))
$literalSleeps = 0
$scaledSleeps = 0
foreach ($line in ($commonLines + $testsLines + $entryLines)) {
    if ($line -match 'Start-Sleep -Milliseconds \(Get-DelayMs') { $literalSleeps++ }
    if ($line -match 'Start-Sleep -Milliseconds \(Get-ScaledMs') { $scaledSleeps++ }
}
Write-Output ('Get-DelayMs Start-Sleep={0} Get-ScaledMs Start-Sleep={1} 合计={2}' -f $literalSleeps, $scaledSleeps, ($literalSleeps + $scaledSleeps))

Write-Output ''
Write-Output '=== 7) -ListTests 干跑 ==='
$listOutput = @(& powershell -NoProfile -ExecutionPolicy Bypass -File $Entry -ListTests 2>&1)
$listExit = $LASTEXITCODE
Write-Output ('exit={0}' -f $listExit)
$listOutput | ForEach-Object { Write-Output $_ }
$listNames = @($listOutput | ForEach-Object { if ($_ -match '^\d{2}\s+(\S+)$') { $matches[1] } })
Write-Output ('列表项={0} 与注册表一致={1}' -f $listNames.Count, (($listNames.Count -eq $regNames.Count) -and (@(Compare-Object $listNames $regNames -SyncWindow 0).Count -eq 0)))

if (-not $parseOk -or -not $keysSame -or -not $shotsSame -or -not $regSame -or $listExit -ne 0) {
    exit 1
}
exit 0
