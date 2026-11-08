param(
    [string]$Root = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build')
)

# 清除构建产物上的 Zone.Identifier（Mark of the Web）并校验。
# 症状：Explorer 双击 exe 弹出「打开文件 - 安全警告 / 无法验证发布者」。
# 该弹窗由 Attachment Manager 在文件带 Zone.Identifier 时触发；本脚本负责：
#   1) 删掉所有 exe/dll 的 Zone.Identifier 流；
#   2) 复核确实一个都不剩（失败则 exit 1，供 CI/自检当门禁）。
# 注意：这不是"给系统装证书"的绕过方案——本仓库禁止那条路。

$ErrorActionPreference = 'Stop'
if (-not (Test-Path $Root)) { Write-Host "no build dir: $Root"; exit 1 }

$files = Get-ChildItem -Path $Root -Recurse -Include *.exe, *.dll -File -ErrorAction SilentlyContinue
$stripped = 0
foreach ($f in $files) {
    $streams = Get-Item $f.FullName -Stream * -ErrorAction SilentlyContinue |
        Where-Object { $_.Stream -ne ':$DATA' } |
        Select-Object -ExpandProperty Stream
    if ($streams -contains 'Zone.Identifier') {
        Remove-Item -Path $f.FullName -Stream 'Zone.Identifier' -ErrorAction SilentlyContinue
        $stripped++
    }
}

$remaining = @()
foreach ($f in $files) {
    $streams = Get-Item $f.FullName -Stream * -ErrorAction SilentlyContinue |
        Where-Object { $_.Stream -ne ':$DATA' } |
        Select-Object -ExpandProperty Stream
    if ($streams -contains 'Zone.Identifier') { $remaining += $f.FullName }
}

Write-Host ("strip-zone: files={0} stripped={1} remaining={2}" -f $files.Count, $stripped, $remaining.Count)
if ($remaining.Count -gt 0) {
    $remaining | ForEach-Object { Write-Host ("STILL BLOCKED: " + $_) }
    exit 1
}
exit 0