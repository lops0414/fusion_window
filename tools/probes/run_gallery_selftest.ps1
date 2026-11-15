$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
$log = "$root\artifacts\selftest_release.txt"
Remove-Item -LiteralPath $log -Force -ErrorAction SilentlyContinue
$env:FUSION_GALLERY_SELFTEST = '1'
$env:FUSION_GALLERY_LOG = $log
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$p = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
$p | Wait-Process -Timeout 400 -ErrorAction SilentlyContinue
if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
Start-Sleep -Milliseconds 600
Remove-Item Env:FUSION_GALLERY_SELFTEST -ErrorAction SilentlyContinue
Remove-Item Env:FUSION_GALLERY_LOG -ErrorAction SilentlyContinue
'  --- 关键行 ---'
Get-Content $log | Select-String -Pattern 'draw firstMs|host edit notify|typed overflow|wheel keeps caret|FAIL|failures=' | ForEach-Object { '  ' + $_.Line.Trim() }
'  --- 最后两行 ---'
Get-Content $log | Select-Object -Last 2 | ForEach-Object { '  ' + $_.Trim() }