# 全量构建包装（始终并行）。
#
# 默认 `cmake --build build --config Release` 在 VS 生成器下是**串行**的（本机实测 9.33 min）；
# 这个脚本始终带 `--parallel`（映射为 MSBuild `/m:N`），是 BUILD_PERF 里 2.84 min 的那条路径。
#
# 用法：
#   .\build.ps1                 # Release 并行全量
#   .\build.ps1 -Configuration Debug
#   .\build.ps1 -Clean          # 干净全量（计时/验收用）
#   .\build.ps1 -Jobs 11        # 手动限制并行度
#   .\build.ps1 -Targets ui_gallery fusion_window
param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [switch]$Clean,
    [int]$Jobs = 0,
    [string[]]$Targets = @()
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if ($Jobs -le 0) {
    $Jobs = [Environment]::ProcessorCount
}
$cmakeArgs = @('--build', (Join-Path $root 'build'), '--config', $Configuration, '--parallel', $Jobs)
if ($Clean) {
    $cmakeArgs += '--clean-first'
}
foreach ($target in $Targets) {
    $cmakeArgs += @('--target', $target)
}
Push-Location $root
try {
    Write-Host ("[build] config={0} jobs={1} clean={2} targets={3}" -f $Configuration, $Jobs, [int]$Clean.IsPresent, ($Targets -join ','))
    & cmake @cmakeArgs
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}