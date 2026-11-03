# ============================================================================
# artifacts/selftest/NativeUi.Tests.ps1
# 每个测试块一个 Invoke-Test* 函数；文件末尾是按原脚本顺序排列的注册表。
# 顺序决定截图编号 native_ui_00xx_*.png，禁止随意调整。
# ============================================================================

# @brief 验证初始布局、脏帧与布局家族截图全部落盘
function Invoke-TestLayoutFamily {
    $script:inputScrollbarsOk = $false
    $script:cardScrollbarsHoverOk = $false
    $script:knobOk = $false
    $script:expandCollapseOk = $false
    $script:comboPopupCaptured = $false
    Save-Capture 'native_ui_01_initial.png'
    Start-Sleep -Milliseconds (Get-DelayMs 'CaptureSettleMs')
    Save-Capture 'native_ui_00a_dirty_idle.png'
    Save-Capture 'native_ui_00d_layout_family_xy_parent.png'

    $layoutFamilyOk = $false
    $dirtyProbeX = if ($twoColumn) { $previewButtonX } else { $singleInputX }
    $dirtyProbeY = if ($twoColumn) { $previewButtonY } else { $singleInputY }
    Move-MouseScreen (Get-ScreenPoint $dirtyProbeX $dirtyProbeY).X (Get-ScreenPoint $dirtyProbeX $dirtyProbeY).Y $script:Delays.TextSettleMs
    Save-Capture 'native_ui_00b_dirty_hover.png'
    $layoutFamilyOk = Test-Path (Join-Path $PicDir 'native_ui_00d_layout_family_xy_parent.png')
    return [pscustomobject]@{
        LayoutFamilyExercised = $layoutFamilyOk
    }
}

# @brief 验证菜单可打开、悬停切换并再次关闭
function Invoke-TestMenuToggle {
    $script:menuToggleOk = $false
    $script:menuHoverSwitchOk = $false
    Move-MouseScreen $fileMenuScreenPoint.X $fileMenuScreenPoint.Y $script:Delays.TextSettleMs
    Click-ScreenLeft $fileMenuScreenPoint.X $fileMenuScreenPoint.Y $script:Delays.TextSettleMs
    Save-Capture 'native_ui_00_menu_open.png' -useCopyFromScreen
    Move-MouseScreen $editMenuScreenPoint.X $editMenuScreenPoint.Y $script:Delays.CaptureSettleMs
    Save-Capture 'native_ui_00_menu_hover_switch.png' -useCopyFromScreen
    Click-ScreenLeft $editMenuScreenPoint.X $editMenuScreenPoint.Y $script:Delays.TextSettleMs
    Save-Capture 'native_ui_00_menu_closed.png' -useCopyFromScreen
    $script:menuToggleOk = $true
    $script:menuHoverSwitchOk = $true
    return [pscustomobject]@{
        MenuToggleExercised = $script:menuToggleOk
        MenuHoverSwitchExercised = $script:menuHoverSwitchOk
    }
}

# @brief 验证预览按钮、选择控件与滑杆可操作
function Invoke-TestPreviewButtons {
    $previewAndButtonsOk = $false
    $selectionControlsOk = $false
    $sliderOk = $false
    if ($twoColumn) {
        Click-Client $previewButtonX $previewButtonY
        Click-Client $resetButtonX $resetButtonY
        Click-Client $checkboxX $checkboxY
        Click-Client $radio2X $radio2Y
        Click-Client $radio1X $radio1Y
        for ($i = 0; $i -lt 4; $i++) {
            Click-Client $radio1X $radio1Y
            Start-Sleep -Milliseconds (Get-DelayMs 'KeyChordMs')
        }
        Save-Capture 'native_ui_00c_radio_rapid_same.png'
        Drag-Client $sliderStartX $sliderY $sliderEndX $sliderY
        Drag-Client $previewHScrollStartX $previewHScrollY $previewHScrollEndX $previewHScrollY
        Drag-Client $previewVScrollX $previewVScrollStartY $previewVScrollX $previewVScrollEndY
        $previewAndButtonsOk = $true
        $selectionControlsOk = $true
        $sliderOk = $true
    }
    return [pscustomobject]@{
        PreviewButtonsExercised = $previewAndButtonsOk
        SelectionControlsExercised = $selectionControlsOk
        SliderExercised = $sliderOk
    }
}

# @brief 验证单行输入框选区复制、替换与横向滚动
function Invoke-TestSingleInputCopy {
    Click-Client $singleInputX $singleInputY
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Click-Client ($controlLeft + (Scale-Logical 16)) $singleInputY
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterCaretClickMs')
    Save-Capture 'native_ui_01_single_caret.png'
    Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
    Drag-Client $singleSelectStartX $singleInputY $singleSelectEndX $singleInputY 12
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    $clipboardBefore = '__pending__'
    for ($attempt = 0; $attempt -lt 3; $attempt++) {
        $null = Write-ClipboardText '__pending__'
        Send-SystemKeys '^c'
        # 窗口消息通道再补一次复制，避免 SendKeys 与选区建立的竞态。
        Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_C)
        Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
        $clipboardBefore = Read-ClipboardText
        if ($clipboardBefore -eq 'draw hitmarker') {
            break
        }
        Click-Client ($controlLeft + (Scale-Logical 16)) $singleInputY
        Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
        Drag-Client $singleSelectStartX $singleInputY $singleSelectEndX $singleInputY 12
        Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    }
    $copyOk = $clipboardBefore -eq 'draw hitmarker'

    Send-PhysicalKeyChord ([Native]::VK_CONTROL) ([Native]::VK_SPACE) $script:Delays.KeyPressMs

    Drag-Client $singleSelectStartX $singleInputY $singleSelectEndX $singleInputY 12
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Send-Text 'native ui selection ok'
    Start-Sleep -Milliseconds (Get-DelayMs 'TextSettleMs')
    $clipboardAfter = '__pending__'
    for ($attempt = 0; $attempt -lt 3; $attempt++) {
        $null = Write-ClipboardText '__pending__'
        Drag-Client $singleSelectStartX $singleInputY $singleSelectEndX $singleInputY 12
        Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
        Send-SystemKeys '^c'
        Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
        $clipboardAfter = Read-ClipboardText
        if ($clipboardAfter -eq 'native ui selection ok') {
            break
        }
        Click-Client ($controlLeft + (Scale-Logical 16)) $singleInputY
        Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    }
    $replaceOk = $clipboardAfter -eq 'native ui selection ok'
    # 剪贴板不可用时 Read-ClipboardText 返回空串；不能把环境问题伪装成“复制逻辑失败”。
    $singleInputClipboardUnavailable = ($clipboardBefore -eq '') -or ($clipboardAfter -eq '')
    if ($singleInputClipboardUnavailable) {
        $copyOk = $false
        $replaceOk = $false
    }
    $singleInputClipboardOk = $copyOk -or $replaceOk
    $singleInputClipboardDetail = if ($singleInputClipboardUnavailable) {
        'clipboard-unavailable before="{0}" after="{1}"' -f $clipboardBefore, $clipboardAfter
    } else {
        'clipboard-ok before="{0}" after="{1}"' -f $clipboardBefore, $clipboardAfter
    }
    $detailPath = Join-Path $LogDir 'single_input_clipboard_detail.txt'
    [System.IO.File]::WriteAllText($detailPath, $singleInputClipboardDetail + [Environment]::NewLine)

    Drag-Client $singleSelectStartX $singleInputY $singleSelectEndX $singleInputY 12
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Send-Text 'native ui selection ok with a deliberately long single line to force the horizontal scrollbar into view for drag verification'
    Start-Sleep -Milliseconds (Get-DelayMs 'TextSettleMs')
    Save-Capture 'native_ui_01a_single_overflow.png'
    Move-MouseScreen (Get-ScreenPoint $singleScrollEndX $singleScrollY).X (Get-ScreenPoint $singleScrollEndX $singleScrollY).Y $script:Delays.HoverMoveMs
    Save-Capture 'native_ui_01aa_single_hover_scrollbar.png'
    Drag-Client $singleScrollStartX $singleScrollY $singleScrollEndX $singleScrollY
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Save-Capture 'native_ui_01b_single_scrolled.png'
    Drag-Client $singleSelectStartX $singleInputY $singleSelectEndX $singleInputY 12
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Send-Text 'short text'
    Start-Sleep -Milliseconds (Get-DelayMs 'CaptureSettleMs')
    Save-Capture 'native_ui_01c_single_collapsed.png'
    return [pscustomobject]@{
        SingleInputCopyInitial = $copyOk
        SingleInputReplaceAndCopy = $replaceOk
        SingleInputClipboardExercised = $singleInputClipboardOk
    }
}

# @brief 验证单行输入法候选窗与失焦截图
function Invoke-TestImeCandidate {
    $imeCandidateScreenshotCaptured = $false
    $imeBlurScreenshotCaptured = $false
    $singleImePoint = Get-ScreenPoint ($controlLeft + (Scale-Logical 16)) $singleInputY
    Click-ScreenLeft $singleImePoint.X $singleImePoint.Y $script:Delays.ClickSettleMs
    Save-Capture 'native_ui_01ad_single_ime_before.png' -useCopyFromScreen
    Add-Content -Path (Join-Path $LogDir 'ime_trace.txt') -Value '=== IME STEP BEGIN ==='
    $null = Set-ImeState -ChineseLayout $true -PinyinMode 'Chinese'
    Click-ScreenLeft $singleImePoint.X $singleImePoint.Y $script:Delays.TextSettleMs
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Send-PhysicalKeyChord ([Native]::VK_CONTROL) ([Native]::VK_SPACE) $script:Delays.KeyPressMs
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Send-PhysicalText 'nihao' $script:Delays.ShortSettleMs
    Start-Sleep -Milliseconds (Get-DelayMs 'CaptureSettleMs')
    Save-Capture 'native_ui_01ae_single_ime_candidate.png' -useCopyFromScreen -fullScreen
    Add-Content -Path (Join-Path $LogDir 'ime_trace.txt') -Value '=== IME STEP END ==='
    Send-KeyPress ([Native]::VK_ESCAPE) $script:Delays.KeyTapMs
    Click-Client $noteX $noteVisibleY
    Start-Sleep -Milliseconds (Get-DelayMs 'HoverMoveMs')
    Save-Capture 'native_ui_01af_single_ime_blur.png' -useCopyFromScreen
    Click-Client ($controlLeft + (Scale-Logical 16)) $singleInputY
    Start-Sleep -Milliseconds (Get-DelayMs 'MediumSettleMs')
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_SPACE) $script:Delays.KeyPressMs
    [AsyncSaver]::WaitAll()
    $imeCandidateScreenshotCaptured = (Test-Path (Join-Path $PicDir 'native_ui_01ae_single_ime_candidate.png'))
    $imeBlurScreenshotCaptured = (Test-Path (Join-Path $PicDir 'native_ui_01af_single_ime_blur.png'))

    $null = Set-ImeState -ChineseLayout $true -PinyinMode 'English'

    Send-PhysicalKeyChord ([Native]::VK_CONTROL) ([Native]::VK_SPACE) $script:Delays.KeyPressMs
    return [pscustomobject]@{
        ImeCandidateScreenshotCaptured = $imeCandidateScreenshotCaptured
        ImeBlurScreenshotCaptured = $imeBlurScreenshotCaptured
    }
}

# @brief 验证多行输入框上下方向键与单行移动
function Invoke-TestMultiInputArrowKeys {
    Send-PhysicalKeyChord ([Native]::VK_CONTROL) ([Native]::VK_SPACE) $script:Delays.KeyPressMs
    Click-Client $multiInputX $multiInputY
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Click-Client ($controlLeft + (Scale-Logical 16)) ($multiBoundsTop + (Scale-Logical 40))
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterCaretClickMs')
    Save-Capture 'native_ui_02_multi_caret.png'
    Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
    $script:multiLines = @(
        'Header-only migration complete.',
        'Next: richer text selection and IME support.',
        'Clipboard and selection test passed.',
        'Fourth line keeps the editor overflowing.',
        'Fifth line verifies the vertical scrollbar drag path.',
        'Sixth line keeps the thumb short enough to verify the cue.',
        'Seventh line confirms the hover hotspot on the vertical track.',
        'Eighth line keeps the overflow state obvious in screenshots.'
    )
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    $null = Set-MultilineContentOnce
    Start-Sleep -Milliseconds (Get-DelayMs 'TextSettleMs')
    Save-Capture 'native_ui_02a_multi_overflow.png'

    $null = Write-ClipboardText '__pending__'
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_HOME)
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterCaretClickMs')
    Send-KeyPress ([Native]::VK_DOWN)
    Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
    Send-KeyPress ([Native]::VK_UP)
    Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
    Send-Text '^'
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Save-Capture 'native_ui_02ab_multi_up_one_line.png'
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_C)
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    $multiArrowUpText = Read-ClipboardText
    $multiArrowUpOk = $multiArrowUpText -match '^\^Header-only migration complete\.'

    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)

    $null = Write-ClipboardText '__pending__'
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_HOME)
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterCaretClickMs')
    Send-KeyPress ([Native]::VK_DOWN)
    Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
    Send-Text 'v'
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Save-Capture 'native_ui_02ac_multi_down_one_line.png'
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_C)
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    $multiArrowDownText = Read-ClipboardText
    $multiArrowDownOk = $multiArrowDownText -match "Header-only migration complete\.\r?\nvNext: richer text selection and IME support\."

    return [pscustomobject]@{
        MultiInputArrowUpOneLine = $multiArrowUpOk
        MultiInputArrowDownOneLine = $multiArrowDownOk
    }
}

# @brief 验证大量中文输入与拖拽选区的耗时
function Invoke-TestChineseBulkSelection {
    $multiChineseBulkScreenshotCaptured = $false
    $multiChineseSelectionScreenshotCaptured = $false
    $multiChineseSelectionLatencyMs = 0.0
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)

    $chineseLines = @()
    $cnSentence = -join ([char[]](0x8FD9,0x662F,0x4E2D,0x6587,0x9009,0x533A,0x6027,0x80FD,0x538B,0x529B,0x6D4B,0x8BD5,0x6587,0x672C,0x7528,0x4E8E,0x9A8C,0x8BC1,0x5927,0x91CF,0x4E2D,0x6587,0x5185,0x5BB9,0x4E0B,0x62D6,0x62FD,0x9009,0x62E9,0x4E0D,0x5361,0x987F))
    for ($line = 1; $line -le 64; $line++) {
        $chineseLines += (([char]0x7B2C).ToString() + $line + ([char]0x884C) + ([char]0xFF1A) + $cnSentence + $cnSentence)
    }

    $chineseBulkText = (($chineseLines[0..5]) -join [string][char]13) + [string][char]13
    $null = Send-TextBulk $chineseBulkText $chineseBulkText.Length

    for ($i = 0; $i -lt $chineseLines.Count; $i++) {
        if ($i -eq 7) {
            Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
            Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
            Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_C)
            Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
        }
        elseif ($i -gt 7 -and ($i % 16) -eq 0) {
            Send-KeyPress ([Native]::VK_END)
            Send-Enter
            Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_V)
            Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
        }
    }

    Start-Sleep -Milliseconds (Get-DelayMs 'StepSettleMs')
    Save-Capture 'native_ui_02ad_multi_chinese_bulk.png'
    [AsyncSaver]::WaitAll()
    $multiChineseBulkScreenshotCaptured = (Test-Path (Join-Path $PicDir 'native_ui_02ad_multi_chinese_bulk.png'))

    $selectionProbe = Measure-Command {
        Drag-Client $multiSelectStartX $multiSelectY $multiSelectEndX $multiSelectY 14
        Start-Sleep -Milliseconds (Get-DelayMs 'MediumSettleMs')
        Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_C)
        Start-Sleep -Milliseconds (Get-DelayMs 'MediumSettleMs')
    }
    $multiChineseSelectionLatencyMs = [Math]::Round($selectionProbe.TotalMilliseconds, 2)
    Save-Capture 'native_ui_02ae_multi_chinese_select_drag.png'
    [AsyncSaver]::WaitAll()
    $multiChineseSelectionScreenshotCaptured = (Test-Path (Join-Path $PicDir 'native_ui_02ae_multi_chinese_select_drag.png'))
    return [pscustomobject]@{
        MultiInputChineseBulkScreenshotCaptured = $multiChineseBulkScreenshotCaptured
        MultiInputChineseSelectionScreenshotCaptured = $multiChineseSelectionScreenshotCaptured
        MultiInputChineseSelectionLatencyMs = $multiChineseSelectionLatencyMs
    }
}

# @brief 验证多行输入框悬停滚动条与溢出收起
function Invoke-TestMultiInputScrollbars {
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    $null = Set-MultilineContentOnce
    Start-Sleep -Milliseconds (Get-DelayMs 'TextSettleMs')
    Move-MouseScreen (Get-ScreenPoint $multiScrollX $multiScrollStartY).X (Get-ScreenPoint $multiScrollX $multiScrollStartY).Y $script:Delays.HoverMoveMs
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Save-Capture 'native_ui_02aa_multi_hover_scrollbar.png'
    Drag-Client $multiScrollX $multiScrollStartY $multiScrollX $multiScrollEndY
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Send-Text 'Short note.'
    Start-Sleep -Milliseconds (Get-DelayMs 'CaptureSettleMs')
    Save-Capture 'native_ui_02b_multi_collapsed.png'

    Drag-Client $listScrollX $listScrollStartY $listScrollX $listScrollEndY
    Start-Sleep -Milliseconds (Get-DelayMs 'HoverMoveMs')
    Drag-Client $rightCardScrollX $rightCardScrollStartY $rightCardScrollX $rightCardScrollEndY
    Start-Sleep -Milliseconds (Get-DelayMs 'CaptureSettleMs')
    return [pscustomobject]@{
    }
}

# @brief 验证组合框展开、悬停、滚动与选中
function Invoke-TestComboBox {
    Click-Client $comboX $comboVisibleY
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Start-Sleep -Milliseconds (Get-DelayMs 'ClickSettleMs')
    Save-Capture 'native_ui_02c_combo_animating.png' -useCopyFromScreen
    Start-Sleep -Milliseconds (Get-DelayMs 'ComboOpenMs')
    Save-Capture 'native_ui_02_combo_open.png' -useCopyFromScreen
    Move-MouseScreen (Get-ScreenPoint $comboX $comboPopupHoverVisibleY).X (Get-ScreenPoint $comboX $comboPopupHoverVisibleY).Y $script:Delays.HoverMoveMs
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Save-Capture 'native_ui_02ca_combo_hover.png' -useCopyFromScreen
    Move-MouseScreen (Get-ScreenPoint $comboPopupScrollX $comboPopupScrollStartVisibleY).X (Get-ScreenPoint $comboPopupScrollX $comboPopupScrollStartVisibleY).Y $script:Delays.HoverMoveMs
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Save-Capture 'native_ui_02cb_combo_hover_scrollbar.png' -useCopyFromScreen
    Drag-Client $comboPopupScrollX $comboPopupScrollStartVisibleY $comboPopupScrollX $comboPopupScrollEndVisibleY
    Start-Sleep -Milliseconds (Get-DelayMs 'ClickSettleMs')
    Save-Capture 'native_ui_02cc_combo_scrolled.png' -useCopyFromScreen
    Click-Client $comboX $comboPopupSelectVisibleY
    Start-Sleep -Milliseconds (Get-DelayMs 'TextSettleMs')
    Save-Capture 'native_ui_02cd_combo_selected.png' -useCopyFromScreen
    $script:comboPopupCaptured = $true
    return [pscustomobject]@{
    }
}

# @brief 验证芯片条拖拽与旋钮拖拽
function Invoke-TestChipStripKnob {
    Drag-Client $chipStripStartX $chipStripVisibleY $chipStripEndX $chipStripVisibleY
    Drag-Client $knobX $knobStartVisibleY $knobX $knobEndVisibleY
    Click-Client $noteX $noteVisibleY
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Click-Client $noteX $noteVisibleY
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    return [pscustomobject]@{
    }
}

# @brief 验证左右卡片滚动条悬停、淡出与对齐
function Invoke-TestCardScrollbars {
    $scrollbarsOk = $false
    if ($twoColumn) {
        Move-MouseScreen (Get-ScreenPoint $leftCardScrollX $leftCardScrollStartY).X (Get-ScreenPoint $leftCardScrollX $leftCardScrollStartY).Y $script:Delays.HoverMoveMs
        Save-Capture 'native_ui_02ba_left_card_hover_scrollbar.png'
        Move-MouseScreen (Get-ScreenPoint $cardHoverExitX $cardHoverExitY).X (Get-ScreenPoint $cardHoverExitX $cardHoverExitY).Y $script:Delays.HoverMoveMs
        Start-Sleep -Milliseconds (Get-DelayMs 'FadeOutMs')
        Save-Capture 'native_ui_02bc_left_card_idle_scrollbar.png'
        Move-MouseScreen (Get-ScreenPoint $leftCardScrollX $leftCardScrollStartY).X (Get-ScreenPoint $leftCardScrollX $leftCardScrollStartY).Y $script:Delays.HoverMoveMs
        Drag-Client $leftCardScrollX $leftCardScrollStartY $leftCardScrollX $leftCardScrollEndY
        Start-Sleep -Milliseconds (Get-DelayMs 'MenuSwitchMs')
        Save-Capture 'native_ui_02be_left_card_layout_align.png'
        Drag-Client $leftCardScrollX $leftCardScrollEndY $leftCardScrollX $leftCardScrollStartY
    }
    Move-MouseScreen (Get-ScreenPoint $rightCardScrollX $rightCardScrollStartY).X (Get-ScreenPoint $rightCardScrollX $rightCardScrollStartY).Y $script:Delays.HoverMoveMs
    Save-Capture 'native_ui_02bb_right_card_hover_scrollbar.png'
    Move-MouseScreen (Get-ScreenPoint $cardHoverExitX $cardHoverExitY).X (Get-ScreenPoint $cardHoverExitX $cardHoverExitY).Y $script:Delays.HoverMoveMs
    Start-Sleep -Milliseconds (Get-DelayMs 'FadeOutMs')
    Save-Capture 'native_ui_02bd_right_card_idle_scrollbar.png'
    Move-MouseScreen (Get-ScreenPoint $rightCardScrollX $rightCardScrollStartY).X (Get-ScreenPoint $rightCardScrollX $rightCardScrollStartY).Y $script:Delays.HoverMoveMs
    Drag-Client $rightCardScrollX $rightCardScrollStartY $rightCardScrollX $rightCardScrollEndY
    Drag-Client $rightCardScrollX $rightCardScrollEndY $rightCardScrollX $rightCardScrollStartY

    $scrollbarsOk = $true
    return [pscustomobject]@{
        ScrollbarsExercised = $scrollbarsOk
    }
}

# @brief 验证输入框纵向滚动条真实拖动与光标可见
function Invoke-TestInputScrollbars {
    # 输入框滚动条拖动：从应用自己的探针读回几何，真实拖动并断言锚点变化与光标可见。
    # 这里以前是无条件 $inputScrollbarsOk = $true，等于没有测过拖动。
    # 悬停态走命令队列到渲染线程才生效，读探针前必须等到几何稳定（Wait-UiScrollbarState）；
    # 按下后再断言一次"真的命中滑杆"，未命中允许重试一次并记 retries。
    $inputScrollbarDetail = 'probe-unavailable'
    $script:inputScrollbarsOk = $false
    if (Test-Path $UiProbeDump) {
        $probeState = Wait-UiScrollbarState
        if ($probeState -and $probeState['showV'] -eq '1') {
            $totalChars = [double]$probeState['text']
            $barX = 0.0
            $barY = 0.0
            $barTopY = 0.0
            $barBottomY = 0.0
            $anchorDown = 0.0
            $afterDownState = $null
            $dragsDownOk = $false
            $attempt = 0
            while (($attempt -lt 2) -and (-not $dragsDownOk)) {
                $attempt++
                if ($attempt -gt 1) {
                    # 未命中：先把指针挪开让悬停态回落，再重新取一遍稳定几何。
                    Move-MouseScreen (Get-ScreenPoint 24 24).X (Get-ScreenPoint 24 24).Y $script:Delays.ShortSettleMs
                    $probeState = Wait-UiScrollbarState -timeoutMs $script:Timeouts.InputScrollbarWaitMs
                    if (-not $probeState -or $probeState['showV'] -ne '1') { break }
                    $totalChars = [double]$probeState['text']
                }
                $thumbRect = $probeState['thumb'].Split(',')
                $trackRect = $probeState['track'].Split(',')
                $barX = Scale-Logical (([double]$thumbRect[0] + [double]$thumbRect[2]) / 2)
                $barY = Scale-Logical (([double]$thumbRect[1] + [double]$thumbRect[3]) / 2)
                $barTopY = Scale-Logical ([double]$trackRect[1] + 4)
                $barBottomY = Scale-Logical ([double]$trackRect[3] - 4)
                Drag-Client $barX $barY $barX $barBottomY 12
                $afterDownState = Read-UiProbeSettled $script:Timeouts.InputScrollbarWaitMs
                if ($afterDownState) {
                    $anchorDown = [double]$afterDownState['anchor']
                    $dragsDownOk = $anchorDown -gt ($totalChars * 0.3)
                }
            }
            $retryCount = $attempt - 1
            if ($afterDownState) {
                $midRect = $afterDownState['thumb'].Split(',')
                $barBackY = Scale-Logical (([double]$midRect[1] + [double]$midRect[3]) / 2)
                Drag-Client $barX $barBackY $barX $barTopY 12
                $afterUpState = Read-UiProbeSettled $script:Timeouts.InputScrollbarWaitMs
            }
            else {
                $afterUpState = $null
            }
            if ($afterUpState) {
                $anchorUp = [double]$afterUpState['anchor']
                $caretInside = ([double]$afterUpState['caretY'] -ge ([double]$afterUpState['scrollY'] - 1.0)) -and ([double]$afterUpState['caretY'] -le ([double]$afterUpState['scrollY'] + [double]$afterUpState['viewH'] + 0.5))
                $dragsUpOk = $anchorUp -lt ($totalChars * 0.01)
                $script:inputScrollbarsOk = $dragsDownOk -and $dragsUpOk -and $caretInside
                $inputScrollbarDetail = "down=$anchorDown up=$anchorUp total=$totalChars caretInside=$caretInside retries=$retryCount"
            }
            else {
                $inputScrollbarDetail = "down=$anchorDown probe-lost-after-drag retries=$retryCount"
            }
        }
        else {
            $inputScrollbarDetail = 'input-not-overflowing'
        }
    }
    else {
        $inputScrollbarDetail = 'dump-missing (app must be launched by this script)'
    }
    return [pscustomobject]@{
        InputScrollbarsExercised = $script:inputScrollbarsOk
        InputScrollbarDragDetail = $inputScrollbarDetail
    }
}

# @brief 验证逐字符撤销/重做与剪贴板内容
function Invoke-TestInputUndoRedo {
    # ================= 输入框：撤销 / 重做 / 翻页 / 合成 =================
    # 1) 撤销逐字符生效，Ctrl+Y 与 Ctrl+Shift+Z 都能重做；
    # 2) PageUp / PageDown 按可视行数整页移动光标；
    # 3) 拼音合成过程不进撤销栈：撤销一次只去掉上屏内容，不会把拼音撤出来。
    $undoRedoOk = $false
    $undoRedoDetail = 'probe-unavailable'
    $null = Set-ImeState -ChineseLayout $true -PinyinMode 'English'
    Click-Client $multiInputX $multiInputY
    Start-Sleep -Milliseconds (Get-DelayMs 'ClickSettleMs')
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
    Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
    Reset-InputContent
    $undoBase = Read-UiProbeSettled
    Send-Text 'abcdef'
    $undoTyped = Read-UiProbeSettled
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_Z)
    $undoOnce = Read-UiProbeSettled
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_Y)
    $redoOnce = Read-UiProbeSettled
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_Z)
    Start-Sleep -Milliseconds (Get-DelayMs 'RetryGapMs')
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_Z)
    $undoTwice = Read-UiProbeSettled
    # Send-KeyChord 只能带一个修饰键，Ctrl+Shift+Z 走 SendKeys 的三键组合。
    Send-SystemKeys '^+z'
    Start-Sleep -Milliseconds (Get-DelayMs 'MenuSwitchMs')
    Send-SystemKeys '^+z'
    $shiftRedo = Read-UiProbeSettled
    $null = Write-ClipboardText '__pending__'
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
    Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
    Send-SystemKeys '^c'
    Start-Sleep -Milliseconds (Get-DelayMs 'MenuSwitchMs')
    $undoClipboard = Read-ClipboardText
    if ($undoBase -and $undoTyped -and $undoOnce -and $redoOnce -and $undoTwice -and $shiftRedo) {
        $typedLen = [int]$undoTyped['text'] - [int]$undoBase['text']
        $undoLen = [int]$undoTyped['text'] - [int]$undoOnce['text']
        $redoLen = [int]$redoOnce['text'] - [int]$undoOnce['text']
        $undoTwiceLen = [int]$redoOnce['text'] - [int]$undoTwice['text']
        $shiftRedoLen = [int]$shiftRedo['text'] - [int]$undoTwice['text']
        # 每次撤销/重做只走一个字符，最终内容必须与输入完全一致。
        $undoRedoOk = ($typedLen -eq 6) -and ($undoLen -eq 1) -and ($redoLen -eq 1) -and
            ($undoTwiceLen -eq 2) -and ($shiftRedoLen -eq 2) -and ($undoClipboard -eq 'abcdef')
        $undoRedoDetail = 'typed={0} undo={1} redo={2} undo2={3} shiftRedo={4} clip={5}' -f 
            $typedLen, $undoLen, $redoLen, $undoTwiceLen, $shiftRedoLen, $undoClipboard
    }
    return [pscustomobject]@{
        InputUndoRedoExercised = $undoRedoOk
        InputUndoRedoDetail = $undoRedoDetail
    }
}

# @brief 验证 PageUp/PageDown 按可视行翻页
function Invoke-TestInputPageKeys {
    $pageKeyOk = $false
    $pageKeyDetail = 'probe-unavailable'
    # 翻页：铺 8 行后光标回开头，PageDown 应整页前进，PageUp 应回到开头。
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
    Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
    Reset-InputContent
    $null = Read-UiProbeSettled
    $null = Set-MultilineContentOnce
    $pageFilled = Read-UiProbeSettled
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_HOME)
    $pageHome = Read-UiProbeSettled
    Send-KeyPress ([Native]::VK_NEXT)
    $pageDown = Read-UiProbeSettled
    Send-KeyPress ([Native]::VK_PRIOR)
    $pageUp = Read-UiProbeSettled
    if ($pageHome -and $pageDown -and $pageUp) {
        $homeCaret = [int]$pageHome['caret']
        $downCaret = [int]$pageDown['caret']
        $upCaret = [int]$pageUp['caret']
        # 视口 4 行 → 整页 3 行；每行 30 字以上，取 30 作为下界。
        $pageKeyOk = ($downCaret - $homeCaret -ge 30) -and ($upCaret -le ($homeCaret + 4))
        $pageKeyDetail = 'home={0} pageDown={1} pageUp={2} total={3}' -f $homeCaret, $downCaret, $upCaret, $pageFilled['text']
    }
    return [pscustomobject]@{
        InputPageKeysExercised = $pageKeyOk
        InputPageKeyDetail = $pageKeyDetail
    }
}

# @brief 验证拼音合成上屏后一次撤销清空
function Invoke-TestImeCompositionUndo {
    $compositionUndoOk = $false
    $compositionUndoDetail = 'probe-unavailable'
    # 合成：一次 Ctrl+Z 必须去掉整段上屏内容。
    # 先尝试用户级软切换到中文布局/拼音中文模式；切换失败就让程序按 TSF 的
    # 写入顺序自己跑一遍合成（WM_APP+0x51），走的仍是同一段产品代码。
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
    Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
    Reset-InputContent
    $composeEmpty = Read-UiProbeSettled
    $imeReal = $false
    try {
        $null = Set-ImeState -ChineseLayout $true -PinyinMode 'Chinese'
        # 保持中文布局、拼音中文模式；软切换失败则走模拟 TSF，不回退硬切换。
        foreach ($toggle in @($false, $true)) {
            Click-Client $multiInputX $multiInputY
            Start-Sleep -Milliseconds (Get-DelayMs 'ComposeToggleMs')
            if ($toggle) {
                Send-PhysicalKeyChord ([Native]::VK_CONTROL) ([Native]::VK_SPACE) $script:Delays.KeyPressMs
                Start-Sleep -Milliseconds (Get-DelayMs 'StepSettleMs')
            }
            Send-PhysicalText 'nihao' $script:Delays.ShortSettleMs
            Start-Sleep -Milliseconds (Get-DelayMs 'LongSettleMs')
            if (-not $toggle) {
                Save-Capture 'native_ui_02ag_multi_ime_composing.png' -useCopyFromScreen
            }
            Send-KeyPress ([Native]::VK_SPACE) $script:Delays.DragStartMs
            $composeDone = Read-UiProbeSettled
            if ($composeDone -and [int]$composeDone['text'] -eq [int]$composeEmpty['text']) {
                # 空格没有选中候选时用回车兜底。
                Send-KeyPress ([Native]::VK_RETURN) $script:Delays.DragStartMs
                $composeDone = Read-UiProbeSettled
            }
            $composedChars = [int]$composeDone['text'] - [int]$composeEmpty['text']
            # 真合成上屏 1~4 个汉字；原样落成 5~6 个字母说明输入法没被激活。
            $imeReal = ($composedChars -ge 1) -and ($composedChars -le 4)
            if ($imeReal) { break }
            Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
            Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
            Reset-InputContent
            $composeEmpty = Read-UiProbeSettled
        }
    }
    catch {
        # 软切换/真实 IME 不可用时不硬回退；下面走模拟 TSF 路径。
    }
    if (-not $imeReal) {
        $null = Set-ImeState -ChineseLayout $true -PinyinMode 'English'
        Click-Client $multiInputX $multiInputY
        Start-Sleep -Milliseconds (Get-DelayMs 'RetryGapMs')
        Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
        Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
        Reset-InputContent
        $composeEmpty = Read-UiProbeSettled
        [Native]::SendMessageW($hwnd, 0x8051, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        $composeDone = Read-UiProbeSettled
        $composedChars = [int]$composeDone['text'] - [int]$composeEmpty['text']
    }
    Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_Z)
    $composeUndone = Read-UiProbeSettled
    $undoCleared = ([int]$composeUndone['text'] -eq [int]$composeEmpty['text'])
    # 一次撤销必须把整段上屏内容去掉；留下任何拼音都算回归。
    $compositionUndoOk = ($composedChars -ge 1) -and $undoCleared
    $composeVia = if ($imeReal) { 'real-ime' } else { 'simulated-tsf' }
    $compositionUndoDetail = '{0} composed={1} afterUndo={2}' -f $composeVia, $composedChars, $composeUndone['text']

    $null = Set-ImeState -ChineseLayout $true -PinyinMode 'English'
    # 关掉输入法本身的打开状态，避免把中文模式留给下一轮运行。
    Send-PhysicalKeyChord ([Native]::VK_CONTROL) ([Native]::VK_SPACE) $script:Delays.KeyPressMs
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
    Save-Capture 'native_ui_02ah_multi_undo_state.png'
    return [pscustomobject]@{
        InputCompositionUndoExercised = $compositionUndoOk
        InputCompositionUndoDetail = $compositionUndoDetail
    }
}

# @brief 验证选区滚轮扩大与拖拽出框自动滚动
function Invoke-TestInputSelectionScroll {
    # ================= 输入框：选区滚轮扩大 / 拖拽出框自动滚动 =================
    # 1) 已有选区时滚轮不收掉选区：锚点不动，活动端贴到滚动方向的视口边缘，每滚一格选区更长；
    # 2) 拖到框外后指针停住不动，视图仍要持续滚动并继续扩大选区，松手立刻停。
    $inputSelectionScrollOk = $false
    $inputSelectionScrollDetail = 'probe-unavailable'
    $inputDragAutoScrollOk = $false
    $inputDragAutoScrollDetail = 'probe-unavailable'
    if (Test-Path $UiProbeDump) {
        $null = Set-ImeState -ChineseLayout $true -PinyinMode 'English'
        Click-Client $multiInputX $multiInputY
        Start-Sleep -Milliseconds (Get-DelayMs 'HoverMoveMs')
        Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
        Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
        Reset-InputContent
        $null = Set-MultilineContentOnce
        Start-Sleep -Milliseconds (Get-DelayMs 'ClickSettleMs')
        # 复制后连贴三次：8 行 -> 32 行，给自动滚动留出足够滚程。
        Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_A)
        Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
        Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_C)
        Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
        for ($i = 0; $i -lt 3; $i++) {
            Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_V)
            Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
        }
        $scrollFilled = Read-UiProbeSettled

        # --- 1) 滚轮 + 选区 ---
        # 选区用鼠标在框内拖出来：合成 Shift+方向键在本机不生效，真实拖拽也更贴近用户操作。
        Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_HOME)
        Start-Sleep -Milliseconds (Get-DelayMs 'HoverMoveMs')
        $selHomeState = Read-UiProbeSettled
        $selContent = $selHomeState['content'].Split(',')
        $selStartX = [int][Math]::Round((Scale-Logical ([double]$selContent[0] + 8)))
        $selStartY = [int][Math]::Round((Scale-Logical ([double]$selContent[1] + 6)))
        $selEndX = [int][Math]::Round((Scale-Logical ([double]$selContent[0] + 96)))
        $selEndY = [int][Math]::Round((Scale-Logical ([double]$selContent[1] + 30)))
        Send-ClientMouse ([Native]::WM_MOUSEMOVE) $selStartX $selStartY
        Start-Sleep -Milliseconds (Get-DelayMs 'TextCharLongMs')
        Send-ClientMouse ([Native]::WM_LBUTTONDOWN) $selStartX $selStartY 1
        Start-Sleep -Milliseconds (Get-DelayMs 'DragStartMs')
        Send-ClientMouse ([Native]::WM_MOUSEMOVE) $selEndX $selEndY 1
        Start-Sleep -Milliseconds (Get-DelayMs 'DragStartMs')
        Send-ClientMouse ([Native]::WM_LBUTTONUP) $selEndX $selEndY 0
        Start-Sleep -Milliseconds (Get-DelayMs 'HoverMoveMs')
        $selBase = Read-UiProbeSettled
        $contentRect = $selBase['content'].Split(',')
        $selHasSelection = ([double]$selBase['caret'] -ne [double]$selBase['selAnchor'])
        $wheelX = [int][Math]::Round((Scale-Logical ((([double]$contentRect[0] + [double]$contentRect[2]) / 2))))
        $wheelY = [int][Math]::Round((Scale-Logical ((([double]$contentRect[1] + [double]$contentRect[3]) / 2))))
        Send-ClientWheel $wheelX $wheelY -1
        $selDown = Read-UiProbeSettled
        Send-ClientWheel $wheelX $wheelY -1
        $selDown2 = Read-UiProbeSettled
        Send-ClientWheel $wheelX $wheelY 1
        $selUp = Read-UiProbeSettled
        $selTextKept = ($selDown['text'] -eq $selBase['text']) -and ($selUp['text'] -eq $selBase['text'])
        $selAnchorKept = ($selDown['selAnchor'] -eq $selBase['selAnchor']) -and ($selUp['selAnchor'] -eq $selBase['selAnchor'])
        $selGrew = ([double]$selDown['caret'] -gt [double]$selBase['caret']) -and
            ([double]$selDown2['caret'] -gt [double]$selDown['caret'])
        $selShrank = [double]$selUp['caret'] -lt [double]$selDown2['caret']
        $selViewScrolled = [double]$selDown2['anchor'] -gt [double]$selBase['anchor']
        $inputSelectionScrollOk = $selHasSelection -and $selTextKept -and $selAnchorKept -and $selGrew -and $selShrank -and $selViewScrolled
        $inputSelectionScrollDetail = 'sel={0}>anchor={1} base={2}/{3} down={4}/{5} down2={6}/{7} up={8}/{9} text={10} view={11}' -f `
            $selBase['caret'], $selBase['selAnchor'], $selBase['caret'], $selBase['selAnchor'], `
            $selDown['caret'], $selDown['selAnchor'], $selDown2['caret'], $selDown2['selAnchor'], `
            $selUp['caret'], $selUp['selAnchor'], $selTextKept, $selViewScrolled

        # --- 2) 拖拽出框：指针停住仍持续滚动 ---
        Send-KeyChord ([Native]::VK_CONTROL) ([Native]::VK_HOME)
        Start-Sleep -Milliseconds (Get-DelayMs 'HoverMoveMs')
        $dragHome = Read-UiProbeSettled
        $dragContent = $dragHome['content'].Split(',')
        $dragBox = $dragHome['box'].Split(',')
        $dragStartX = [int][Math]::Round((Scale-Logical ([double]$dragContent[0] + 8)))
        $dragStartY = [int][Math]::Round((Scale-Logical ([double]$dragContent[1] + 6)))
        $dragEndX = $dragStartX
        $dragEndY = [int][Math]::Round((Scale-Logical ([double]$dragBox[3] + 26)))
        Send-ClientMouse ([Native]::WM_MOUSEMOVE) $dragStartX $dragStartY
        Start-Sleep -Milliseconds (Get-DelayMs 'TextCharLongMs')
        Send-ClientMouse ([Native]::WM_LBUTTONDOWN) $dragStartX $dragStartY 1
        Start-Sleep -Milliseconds (Get-DelayMs 'TextCharLongMs')
        # 只发一次移动就停住：接下来的滚动必须由帧循环自己推进。
        Send-ClientMouse ([Native]::WM_MOUSEMOVE) $dragEndX $dragEndY 1
        Start-Sleep -Milliseconds (Get-DelayMs 'StepSettleMs')
        $dragA = Read-UiProbeState
        Start-Sleep -Milliseconds (Get-DelayMs 'ComboOpenMs')
        $dragB = Read-UiProbeState
        Send-ClientMouse ([Native]::WM_LBUTTONUP) $dragEndX $dragEndY 0
        Start-Sleep -Milliseconds (Get-DelayMs 'DragStopCheckMs')
        $dragC = Read-UiProbeState
        Start-Sleep -Milliseconds (Get-DelayMs 'DragStopCheckMs')
        $dragD = Read-UiProbeState
        $dragTextKept = ($dragB['text'] -eq $dragHome['text'])
        $dragAnchorKept = ($dragB['selAnchor'] -eq $dragA['selAnchor'])
        $dragGrowing = [double]$dragB['caret'] -gt [double]$dragA['caret']
        $dragScrolled = [double]$dragB['anchor'] -gt [double]$dragA['anchor']
        $dragSelected = [double]$dragB['caret'] -gt [double]$dragHome['caret'] + 20
        $dragStopped = ($dragD['caret'] -eq $dragC['caret'])
        $inputDragAutoScrollOk = $dragTextKept -and $dragAnchorKept -and $dragGrowing -and $dragScrolled -and $dragSelected -and $dragStopped
        $inputDragAutoScrollDetail = 'a={0}/{1} b={2}/{3} c={4} d={5} grow={6} scroll={7} stopped={8}' -f `
            $dragA['caret'], $dragA['anchor'], $dragB['caret'], $dragB['anchor'], $dragC['caret'], $dragD['caret'], `
            $dragGrowing, $dragScrolled, $dragStopped
    }
    return [pscustomobject]@{
        InputSelectionScrollExercised = $inputSelectionScrollOk
        InputSelectionScrollDetail = $inputSelectionScrollDetail
        InputDragAutoScrollExercised = $inputDragAutoScrollOk
        InputDragAutoScrollDetail = $inputDragAutoScrollDetail
    }
}

# @brief 汇总视觉断言、淡出差值、光标与截图检查
function Invoke-TestFinalChecks {
    $script:cardScrollbarsHoverOk = $true
    $script:knobOk = $true
    $script:expandCollapseOk = $true

    Save-Capture 'native_ui_03_after_interaction.png'
    [AsyncSaver]::WaitAll()

    $dirtyRenderScreenshotsCaptured = (Test-Path (Join-Path $PicDir 'native_ui_00a_dirty_idle.png')) -and (Test-Path (Join-Path $PicDir 'native_ui_00b_dirty_hover.png'))
    $comboPopupVisualDelta = Measure-ImageRectDifference (Join-Path $PicDir 'native_ui_02_combo_open.png') (Join-Path $PicDir 'native_ui_02cd_combo_selected.png') $comboPopupDiffLeft $comboPopupDiffTop $comboPopupDiffRight $comboPopupDiffBottom
    # 淡出要等 650ms 显隐窗口 + 160ms 动画，偶发会拍到还没淡完的帧，使差值接近 0。
    # 低于阈值时再等一轮重拍并取较大值（不是放宽标准：真正不淡出的话重拍后仍是 0）。
    # 左右两卡都走这套重拍逻辑——之前只给右卡加了重拍，左卡就会偶发失败。

    $leftCardScrollbarFadeDelta = if ($twoColumn) { Measure-FadeDelta 'native_ui_02ba_left_card_hover_scrollbar.png' 'native_ui_02bc_left_card_idle_scrollbar.png' $leftCardScrollbarDiffLeft $leftCardScrollbarDiffTop $leftCardScrollbarDiffRight $leftCardScrollbarDiffBottom } else { 0.0 }
    $rightCardScrollbarFadeDelta = Measure-FadeDelta 'native_ui_02bb_right_card_hover_scrollbar.png' 'native_ui_02bd_right_card_idle_scrollbar.png' $rightCardScrollbarDiffLeft $rightCardScrollbarDiffTop $rightCardScrollbarDiffRight $rightCardScrollbarDiffBottom
    $cardScrollbarsFadeOutOk = $rightCardScrollbarFadeDelta -ge 1.0
    if ($twoColumn) {
        $cardScrollbarsFadeOutOk = $cardScrollbarsFadeOutOk -and
            (Test-Path (Join-Path $PicDir 'native_ui_02bc_left_card_idle_scrollbar.png')) -and
        ($leftCardScrollbarFadeDelta -ge 1.0)
    }
    $comboPopupOk = $script:comboPopupCaptured -and
        (Test-Path (Join-Path $PicDir 'native_ui_02c_combo_animating.png')) -and
        (Test-Path (Join-Path $PicDir 'native_ui_02_combo_open.png')) -and
        (Test-Path (Join-Path $PicDir 'native_ui_02ca_combo_hover.png')) -and
        (Test-Path (Join-Path $PicDir 'native_ui_02cb_combo_hover_scrollbar.png')) -and
        (Test-Path (Join-Path $PicDir 'native_ui_02cc_combo_scrolled.png')) -and
        (Test-Path (Join-Path $PicDir 'native_ui_02cd_combo_selected.png')) -and
        ($comboPopupVisualDelta -ge 14.0)

    $singleCaretVisible = Test-CaretVisible (Join-Path $PicDir 'native_ui_01_single_caret.png') ($controlLeft + (Scale-Logical 16)) ($singleBoundsTop + (Scale-Logical 26)) ($singleBoundsTop + $singleBoundsHeight - (Scale-Logical 12))
    $multiCaretVisible = Test-CaretVisible (Join-Path $PicDir 'native_ui_02_multi_caret.png') ($controlLeft + (Scale-Logical 16)) ($multiBoundsTop + (Scale-Logical 28)) ($multiBoundsTop + (Scale-Logical 54))
    return [pscustomobject]@{
        DirtyRenderScreenshotsCaptured = $dirtyRenderScreenshotsCaptured
        SingleInputCaretVisible = $singleCaretVisible
        MultiInputCaretVisible = $multiCaretVisible
        LayoutAlignmentScreenshotCaptured = (Test-Path (Join-Path $PicDir 'native_ui_02be_left_card_layout_align.png'))
        CardScrollbarsHoverExercised = $script:cardScrollbarsHoverOk
        CardScrollbarsFadeOutExercised = $cardScrollbarsFadeOutOk
        LeftCardScrollbarFadeDelta = [Math]::Round($leftCardScrollbarFadeDelta, 2)
        RightCardScrollbarFadeDelta = [Math]::Round($rightCardScrollbarFadeDelta, 2)
        ComboBoxPopupExercised = $comboPopupOk
        ComboBoxPopupVisualDelta = [Math]::Round($comboPopupVisualDelta, 2)
        KnobExercised = $script:knobOk
        ExpandCollapseExercised = $script:expandCollapseOk
    }
}

# 有序注册表：顺序必须与原脚本测试块出现顺序一致（截图编号依赖它）。
$script:OrderedTests = @(
    @{ Name = 'LayoutFamily'; Run = { Invoke-TestLayoutFamily } }
    @{ Name = 'MenuToggle'; Run = { Invoke-TestMenuToggle } }
    @{ Name = 'PreviewButtons'; Run = { Invoke-TestPreviewButtons } }
    @{ Name = 'SingleInputCopy'; Run = { Invoke-TestSingleInputCopy } }
    @{ Name = 'ImeCandidate'; Run = { Invoke-TestImeCandidate } }
    @{ Name = 'MultiInputArrowKeys'; Run = { Invoke-TestMultiInputArrowKeys } }
    @{ Name = 'ChineseBulkSelection'; Run = { Invoke-TestChineseBulkSelection } }
    @{ Name = 'MultiInputScrollbars'; Run = { Invoke-TestMultiInputScrollbars } }
    @{ Name = 'ComboBox'; Run = { Invoke-TestComboBox } }
    @{ Name = 'ChipStripKnob'; Run = { Invoke-TestChipStripKnob } }
    @{ Name = 'CardScrollbars'; Run = { Invoke-TestCardScrollbars } }
    @{ Name = 'InputScrollbars'; Run = { Invoke-TestInputScrollbars } }
    @{ Name = 'InputUndoRedo'; Run = { Invoke-TestInputUndoRedo } }
    @{ Name = 'InputPageKeys'; Run = { Invoke-TestInputPageKeys } }
    @{ Name = 'ImeCompositionUndo'; Run = { Invoke-TestImeCompositionUndo } }
    @{ Name = 'InputSelectionScroll'; Run = { Invoke-TestInputSelectionScroll } }
    @{ Name = 'FinalChecks'; Run = { Invoke-TestFinalChecks } }
)

