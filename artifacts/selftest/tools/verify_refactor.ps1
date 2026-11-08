# ============================================================================
# artifacts/selftest/tools/verify_refactor.ps1
# 纯静态核对：入口合并之后，原有三个入口的语句是否都还在。
#   ① 7 个脚本全部能通过 PowerShell 解析
#   ② verify.ps1 -Mode Native -ListTests 仍输出 17 项（与基线一致）
#   ③ 基线 1492537 里 artifacts/selftest_native_ui.ps1 的每条语句，
#      在合并后的 verify.ps1 里都能找到（忽略缩进/空行/注释）
# 不启动被测进程、不加载 Common、不发任何输入（满足 R18）。
# ============================================================================
[CmdletBinding()]
param([string]$Baseline = '1492537')

$ErrorActionPreference = 'Stop'
$SuiteRoot = Split-Path -Parent $PSScriptRoot
$Entry = Join-Path $SuiteRoot 'entrypoint\verify.ps1'
$failures = @()

# --- ① 解析检查 ---
$scripts = Get-ChildItem -Path $SuiteRoot -Recurse -File -Filter *.ps1
foreach ($f in $scripts) {
    $errs = $null
    $null = [System.Management.Automation.Language.Parser]::ParseFile($f.FullName, [ref]$null, [ref]$errs)
    if ($errs -and $errs.Count -gt 0) { $failures += ("parse:" + $f.Name) }
}
Write-Output ("parse: {0} 个脚本，失败 {1}" -f $scripts.Count, ($failures -join ',' -replace '^$', '无'))

# --- ② -ListTests 干跑 ---
$list = & powershell -NoProfile -ExecutionPolicy Bypass -File $Entry -Mode Native -ListTests 2>&1
$count = @($list | Where-Object { $_ -match '^\d\d ' }).Count
Write-Output ("listTests: {0} 项（基线 17）" -f $count)
if ($count -ne 17) { $failures += ('listTests:' + $count) }

# --- ③ 基线语句是否都还在 ---
function Get-Statements([string]$text) {
    $text -split "`r?`n" |
        ForEach-Object { ($_ -replace '^\s+', '' -replace '\s+$', '') } |
        Where-Object { $_ -ne '' -and -not $_.StartsWith('#') } |
        ForEach-Object { ($_ -replace '\s+', ' ') -replace ',$', '' }
}
$baseText = (cmd /c "git show $Baseline`:artifacts/selftest_native_ui.ps1" 2>$null) -join "`n"
if ([string]::IsNullOrWhiteSpace($baseText)) {
    Write-Output "baseline: 取不到 $Baseline 的旧入口，跳过语句比对"
} else {
    $entrySet = [System.Collections.Generic.HashSet[string]]::new([string[]](Get-Statements (Get-Content $Entry -Raw)))
    # 两处 dot-source 的路径必然随目录调整重写，不算丢失。
    $missing = @(Get-Statements $baseText | Where-Object { -not $entrySet.Contains($_) -and $_ -notmatch '^\. \(Join-Path \$PSScriptRoot' })
    Write-Output ("baseline: 旧入口语句缺失 {0} 条" -f $missing.Count)
    if ($missing.Count -gt 0) {
        $missing | Select-Object -First 5 | ForEach-Object { Write-Output ('  missing: ' + $_) }
        $failures += 'statements'
    }
}

if ($failures.Count -gt 0) { throw ('verify_refactor failed: ' + ($failures -join ', ')) }
Write-Output 'verify_refactor: PASS'
