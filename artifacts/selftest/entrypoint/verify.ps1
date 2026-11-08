# ============================================================================
# fusion_window 自检唯一入口
#
# 三个用例集收拢到这里，-Mode 选跑哪一个（用例体仍在 ../tests/ 下）：
#   Visual      视觉/像素回归（不需要 IME，最安全）
#   GalleryIme  画廊 IME：真实按键 + 截图 + TSF 日志
#   Native      原生 UI 全功能自检（43 项，会驱动真实 IME，受 R18 硬闸限制）
#   All         依次跑 Visual -> GalleryIme -> Native
#
# 例：
#   powershell -NoProfile -ExecutionPolicy Bypass -File .\selftest\entrypoint\verify.ps1 -Mode Visual
#   powershell -NoProfile -ExecutionPolicy Bypass -File .\selftest\entrypoint\verify.ps1 -Mode Native -ListTests
#
# 必须用 Windows PowerShell 5.1（STA + System.Drawing）。
# ============================================================================
[CmdletBinding()]
param(
    [ValidateSet('Native', 'GalleryIme', 'Visual', 'Stats', 'Refactor', 'All')]
    [string]$Mode = 'All',

    # --- Native ---
    # 只打印有序测试名后退出；不加载 Common、不启动 exe、不碰 GUI/IME。
    [switch]$ListTests,
    # 全局延迟倍率：1.0 = 与改造前完全一致。
    [double]$DelayScale = 1.0,
    # 对比用：Send-TextBulk 退化为原逐字符带睡眠路径，默认 OFF。
    [switch]$LegacyTyping,
    # 被测构建没有探针（如基线 4e2f3b8 不写 FUSION_UI_TEST_DUMP）时，默认直接失败；
    # 显式加这个开关才允许降级跑（结果里标 N/A）。
    [switch]$AllowNoProbe,

    # --- GalleryIme ---
    [string]$Keys = 'nihao',
    [string]$Shot = 'gallery_ime.png',
    [switch]$SkipIme,
    [switch]$FullScreen,
    [switch]$NoKeys
)

$SuiteRoot = Split-Path -Parent $PSScriptRoot
$ArtifactsDir = Split-Path -Parent $SuiteRoot

function Test-ModeRequested([string]$name) {
    return $Mode -eq 'All' -or $Mode -eq $name
}

function Invoke-Visual {
    Write-Output '=== Visual.Tests ==='
    . (Join-Path $SuiteRoot 'tests\Visual.Tests.ps1')
}

function Invoke-Stats {
    Write-Output '=== tools/typing_stats ==='
    . (Join-Path $SuiteRoot 'tools\typing_stats.ps1')
}

function Invoke-Refactor {
    Write-Output '=== tools/verify_refactor ==='
    . (Join-Path $SuiteRoot 'tools\verify_refactor.ps1')
}

function Invoke-GalleryIme {
    Write-Output '=== GalleryIme.Tests ==='
    . (Join-Path $SuiteRoot 'tests\GalleryIme.Tests.ps1')
}

function Assert-ImeAllowed {
    # R18 硬闸（2026-11-01 事故后加）：这台机器上跑会驱动真实 IME 的自检，
    # 曾把 ctfmon.exe 打崩 93 次，用户微软拼音整个失效。
    if ($env:FUSION_ALLOW_IME_SELFTEST -ne '1') {
        Write-Host 'R18：禁止在本机运行会驱动真实 IME 的自检。' -ForegroundColor Red
        Write-Host '  这正是 2026-11-01 把 ctfmon 打崩 93 次、导致用户输入法失效的路径。'
        Write-Host '  确需运行：先设置 FUSION_ALLOW_IME_SELFTEST=1，且单次跑、一崩即停；'
        Write-Host '  更好的做法是到虚拟机上跑（见 AGENTS.md R18）。'
        exit 2
    }
}

if ($ListTests) {
    . (Join-Path $SuiteRoot 'tests\NativeUi.Tests.ps1')
    $index = 0
    foreach ($test in $script:OrderedTests) {
        $index++
        Write-Output ('{0:D2} {1}' -f $index, $test.Name)
    }
    exit 0
}

if (Test-ModeRequested 'Visual') { Invoke-Visual }
if (Test-ModeRequested 'GalleryIme') { Invoke-GalleryIme }
if (Test-ModeRequested 'Stats') { Invoke-Stats }
if (Test-ModeRequested 'Refactor') { Invoke-Refactor }
if (Test-ModeRequested 'Native') {
    Assert-ImeAllowed
    Write-Output '=== NativeUi.Tests ==='
    $script:DelayScale = $DelayScale
    $script:LegacyTyping = [bool]$LegacyTyping
    # 与原脚本一致：不把非终止错误升级为终止错误。
    $ErrorActionPreference = 'Continue'

    . (Join-Path $SuiteRoot 'shared\Common.ps1')
    $script:DelayScale = $DelayScale
    $script:LegacyTyping = [bool]$LegacyTyping
    . (Join-Path $SuiteRoot 'tests\NativeUi.Tests.ps1')

    # --- 启动 / 连接被测进程（与原脚本 170-203 行一致）---
    $window = Get-UiWindowProcess
    $launchedByScript = $false
    if (-not $window) {
        if (-not (Test-Path $ExecutablePath)) {
            throw "Executable not found at $ExecutablePath"
        }

        $startedProcess = Start-Process -FilePath $ExecutablePath -WorkingDirectory (Split-Path $ExecutablePath -Parent) -PassThru
        $launchedByScript = $true

        for ($attempt = 0; $attempt -lt $script:Timeouts.LaunchAttempts; $attempt++) {
            Start-Sleep -Milliseconds (Get-DelayMs 'AfterCaretClickMs')
            $window = Get-Process -Id $startedProcess.Id -ErrorAction SilentlyContinue | Where-Object { 
                (Get-GuiWindowHandle -ProcessId $_.Id) -ne [IntPtr]::Zero 
            } | Select-Object -First 1
            if ($window) {
                break
            }
        }
    }

    if (-not $window) {
        throw 'Unable to locate a running fusion_window main window.'
    }

    $hwnd = Get-GuiWindowHandle -ProcessId $window.Id

    if ([Native]::IsIconic($hwnd)) {
        [Native]::ShowWindow($hwnd, [Native]::SW_RESTORE) | Out-Null
        Start-Sleep -Milliseconds (Get-DelayMs 'StepSettleMs')
    }

    [Native]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds (Get-DelayMs 'LongSettleMs')

    # --- 前台自证（R19 同类漏洞）：后台/被抢焦点时键盘输入会打到别的窗口，
    # 结果是一堆用例静默变 null。这里必须硬失败，不许继续跑。
    $foreground = [Native]::GetForegroundWindow()
    if ($foreground -ne $hwnd) {
        $fgPid = 0
        [void][Native]::GetWindowThreadProcessId($foreground, [ref]$fgPid)
        throw ("前台自证失败：被测窗口 hwnd=$hwnd (pid=$($window.Id)) 不是前台，" +
               "当前前台 hwnd=$foreground (pid=$fgPid)。" +
               "键盘用例会静默失败，本脚本必须在前台阻塞运行，不要用后台作业/后台进程启动。")
    }

    # --- 计算界面几何（原脚本 697-902 行；dot-source 以保持变量作用域）---
    . Initialize-UiLayout

    # --- 探针能力自证（R19/R20）：没有探针数据的构建，12 个输入类用例无法判定 ---
    $probeSeen = $null
    for ($probeAttempt = 0; $probeAttempt -lt 20 -and -not $probeSeen; $probeAttempt++) {
        Start-Sleep -Milliseconds 100
        $probeSeen = Read-UiProbeState
    }
    if (-not $probeSeen) {
        $probeMsg = ('被测构建不提供探针数据（FUSION_UI_TEST_DUMP 没有被写入）：' +
                     '主/多行输入框相关 12 项无法判定，"全绿"结论不可信。' +
                     '基线 4e2f3b8 的 main.cpp 只把该环境变量当 WM_APP+0x51 的开关，不写探针文件。')
        Write-Host ($probeMsg + ' 本次继续运行，跑完后据实判定。') -ForegroundColor DarkGray
        Write-Host ('WARNING: ' + $probeMsg + ' 已按 -AllowNoProbe 降级运行。') -ForegroundColor Yellow
    } else {
        Write-Host ('probe: ok  keys=' + (($probeSeen.Keys | Sort-Object) -join ',')) -ForegroundColor DarkGray
    }

    # --- 按注册表顺序执行测试，收集各测试返回的结果对象 ---
    $collected = @{}
    foreach ($test in $script:OrderedTests) {
        $testResult = & $test.Run
        if ($null -ne $testResult) {
            foreach ($property in $testResult.PSObject.Properties) {
                $collected[$property.Name] = $property.Value
            }
        }
    }

    # --- 进程存活 / 退出检查（与原脚本 1591-1605 行一致）---
    $stillAlive = (Get-Process -Id $window.Id -ErrorAction SilentlyContinue) -ne $null
    $closedCleanly = $false
    if ($stillAlive -and $launchedByScript) {
        $null = $window.CloseMainWindow()
        Start-Sleep -Milliseconds (Get-DelayMs 'LongSettleMs')
        try {
            $closedCleanly = $window.WaitForExit((Get-ScaledMs $script:Timeouts.ProcessExitMs))
        }
        catch {
            $closedCleanly = $false
        }
    }
    elseif (-not $launchedByScript) {
        $closedCleanly = $true
    }
    $collected['ProcessAliveAfterUiOps'] = $stillAlive
    $collected['ProcessClosedAfterSelftest'] = $closedCleanly
    $collected['Screenshots'] = $null

    # --- 汇总结果（键名与键顺序与原脚本一致）---
    $result = New-SelftestResult $collected

    $screenshotPaths = @(
        (Join-Path $PicDir 'native_ui_01_initial.png'),
        (Join-Path $PicDir 'native_ui_00a_dirty_idle.png'),
        (Join-Path $PicDir 'native_ui_00b_dirty_hover.png'),
        (Join-Path $PicDir 'native_ui_00d_layout_family_xy_parent.png'),
        (Join-Path $PicDir 'native_ui_00_menu_open.png'),
        (Join-Path $PicDir 'native_ui_00_menu_hover_switch.png'),
        (Join-Path $PicDir 'native_ui_00_menu_closed.png'),
        (Join-Path $PicDir 'native_ui_01_single_caret.png'),
        (Join-Path $PicDir 'native_ui_01a_single_overflow.png'),
        (Join-Path $PicDir 'native_ui_01aa_single_hover_scrollbar.png'),
        (Join-Path $PicDir 'native_ui_01ad_single_ime_before.png'),
        (Join-Path $PicDir 'native_ui_01ae_single_ime_candidate.png'),
        (Join-Path $PicDir 'native_ui_01af_single_ime_blur.png'),
        (Join-Path $PicDir 'native_ui_01b_single_scrolled.png'),
        (Join-Path $PicDir 'native_ui_01c_single_collapsed.png'),
        (Join-Path $PicDir 'native_ui_02_multi_caret.png'),
        (Join-Path $PicDir 'native_ui_02aa_multi_hover_scrollbar.png'),
        (Join-Path $PicDir 'native_ui_02a_multi_overflow.png'),
        (Join-Path $PicDir 'native_ui_02ab_multi_up_one_line.png'),
        (Join-Path $PicDir 'native_ui_02ac_multi_down_one_line.png'),
        (Join-Path $PicDir 'native_ui_02ad_multi_chinese_bulk.png'),
        (Join-Path $PicDir 'native_ui_02ae_multi_chinese_select_drag.png'),
        (Join-Path $PicDir 'native_ui_02b_multi_collapsed.png'),
        (Join-Path $PicDir 'native_ui_02c_combo_animating.png'),
        (Join-Path $PicDir 'native_ui_02_combo_open.png'),
        (Join-Path $PicDir 'native_ui_02ca_combo_hover.png'),
        (Join-Path $PicDir 'native_ui_02cb_combo_hover_scrollbar.png'),
        (Join-Path $PicDir 'native_ui_02cc_combo_scrolled.png'),
        (Join-Path $PicDir 'native_ui_02cd_combo_selected.png')
    )
    if ($twoColumn) {
        $screenshotPaths += (Join-Path $PicDir 'native_ui_02ba_left_card_hover_scrollbar.png')
        $screenshotPaths += (Join-Path $PicDir 'native_ui_02bc_left_card_idle_scrollbar.png')
        $screenshotPaths += (Join-Path $PicDir 'native_ui_02be_left_card_layout_align.png')
    }
    $screenshotPaths += @(
        (Join-Path $PicDir 'native_ui_02bb_right_card_hover_scrollbar.png'),
        (Join-Path $PicDir 'native_ui_02bd_right_card_idle_scrollbar.png'),
        (Join-Path $PicDir 'native_ui_03_after_interaction.png')
    )
    $result.Screenshots = $screenshotPaths -join ';'

    $failures = @()
    if (-not $result.PreviewButtonsExercised) { $failures += 'preview/buttons' }
    if (-not $result.SelectionControlsExercised) { $failures += 'selection-controls' }
    if (-not $result.LayoutFamilyExercised) { $failures += 'layout-family-xy-parent' }
    if ($twoColumn -and -not $result.LayoutAlignmentScreenshotCaptured) { $failures += 'layout-alignment-screenshot' }
    if (-not $result.MenuToggleExercised) { $failures += 'menu-toggle' }
    if (-not $result.MenuHoverSwitchExercised) { $failures += 'menu-hover-switch' }
    if (-not $result.DirtyRenderScreenshotsCaptured) { $failures += 'dirty-render-screenshots' }
    if (-not $result.SingleInputCaretVisible) { $failures += 'single-input-caret' }
    if (-not $result.MultiInputCaretVisible) { $failures += 'multi-input-caret' }
    if (-not $result.MultiInputArrowUpOneLine) { $failures += 'multi-input-arrow-up' }
    if (-not $result.MultiInputArrowDownOneLine) { $failures += 'multi-input-arrow-down' }
    if (-not $result.ImeCandidateScreenshotCaptured) { $failures += 'ime-candidate-screenshot' }
    if (-not $result.ImeBlurScreenshotCaptured) { $failures += 'ime-blur-screenshot' }
    if (-not $result.MultiInputChineseBulkScreenshotCaptured) { $failures += 'multi-input-chinese-bulk-screenshot' }
    if (-not $result.MultiInputChineseSelectionScreenshotCaptured) { $failures += 'multi-input-chinese-selection-screenshot' }
    if (-not $result.SliderExercised) { $failures += 'slider' }
    if (-not $result.ScrollbarsExercised) { $failures += 'scrollbars' }
    if (-not $result.InputScrollbarsExercised) { $failures += 'input-scrollbars' }
    if (-not $result.InputUndoRedoExercised) { $failures += 'input-undo-redo' }
    if (-not $result.InputPageKeysExercised) { $failures += 'input-page-keys' }
    if (-not $result.InputCompositionUndoExercised) { $failures += 'input-composition-undo' }
    if (-not $result.InputSelectionScrollExercised) { $failures += 'input-selection-scroll' }
    if (-not $result.InputDragAutoScrollExercised) { $failures += 'input-drag-autoscroll' }
    if (-not $result.CardScrollbarsHoverExercised) { $failures += 'card-scrollbar-hover' }
    if (-not $result.CardScrollbarsFadeOutExercised) { $failures += 'card-scrollbar-fade-out' }
    if (-not $result.ComboBoxPopupExercised) { $failures += 'combo-popup' }
    if (-not $result.KnobExercised) { $failures += 'knob' }
    if (-not $result.ExpandCollapseExercised) { $failures += 'expand-collapse' }
    if (-not $result.ProcessAliveAfterUiOps) { $failures += 'process-alive' }
    if (-not $result.ProcessClosedAfterSelftest) { $failures += 'process-exit' }

    $result | ConvertTo-Json -Compress

    $resultJson = $result | ConvertTo-Json -Compress
    [System.IO.File]::WriteAllText((Join-Path $LogDir 'selftest_native_ui.last.txt'), $resultJson, [System.Text.Encoding]::Unicode)
    Write-Output $resultJson

    if ($failures.Count -gt 0) {
        throw ('native UI selftest failed: ' + ($failures -join ', '))
    }

    #used: 'powershell -ExecutionPolicy Bypass -File ".\selftest_native_ui.ps1"'


}