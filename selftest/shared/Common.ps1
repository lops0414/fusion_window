# ============================================================================
# artifacts/selftest/Common.ps1
# fusion_window 原生 UI 自检公共库：C# 辅助类型、路径配置、延迟表、窗口/输入/
# 截图/探针工具函数，以及界面几何初始化。本文件由入口脚本 dot-source 加载。
# ============================================================================

# --- C# 辅助类型（与原脚本逐字一致）---

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

Add-Type -ReferencedAssemblies "System.Drawing.dll","System.Windows.Forms.dll" -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Threading.Tasks;

public struct POINT { public int X; public int Y; }
public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }

public static class Native {
    public const int SW_RESTORE = 9;
    public const uint KEYEVENTF_KEYUP = 0x0002;
    public const uint IME_CMODE_NATIVE = 0x0001;
    public const uint WM_MOUSEMOVE = 0x0200;
    public const uint WM_LBUTTONDOWN = 0x0201;
    public const uint WM_LBUTTONUP = 0x0202;
    public const uint WM_MOUSEWHEEL = 0x020A;
    public const uint WM_KEYDOWN = 0x0100;
    public const uint WM_KEYUP = 0x0101;
    public const uint WM_CHAR = 0x0102;
    public const int VK_CONTROL = 0x11;
    public const int VK_SHIFT = 0x10;
    public const int VK_MENU = 0x12;
    public const int VK_HOME = 0x24;
    public const int VK_END = 0x23;
    public const int VK_RETURN = 0x0D;
    public const int VK_ESCAPE = 0x1B;
    public const int VK_SPACE = 0x20;
    public const int VK_UP = 0x26;
    public const int VK_DOWN = 0x28;
    public const int VK_A = 0x41;
    public const int VK_C = 0x43;
    public const int VK_V = 0x56;
    public const int VK_Z = 0x5A;
    public const int VK_Y = 0x59;
    public const int VK_DELETE = 0x2E;
    public const int VK_NEXT = 0x22;
    public const int VK_PRIOR = 0x21;
    
    public const int GW_HWNDNEXT = 2;

    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr hWnd);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool GetClientRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT point);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll", SetLastError = true)] public static extern void mouse_event(uint dwFlags, uint dx, uint dy, uint dwData, UIntPtr dwExtraInfo);
    [DllImport("user32.dll", SetLastError = true)] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool IsIconic(IntPtr hWnd);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdcBlt, uint nFlags);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool PostMessageW(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern short VkKeyScanW(char ch);
    [DllImport("user32.dll")] public static extern IntPtr GetKeyboardLayout(uint idThread);
    [DllImport("imm32.dll")] public static extern IntPtr ImmGetContext(IntPtr hWnd);
    [DllImport("imm32.dll")] public static extern bool ImmReleaseContext(IntPtr hWnd, IntPtr hIMC);
    [DllImport("imm32.dll")] public static extern bool ImmGetConversionStatus(IntPtr hIMC, out uint lpfdwConversion, out uint lpfdwSentence);
    
    [DllImport("user32.dll")] public static extern IntPtr GetTopWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr hWnd, uint uCmd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint lpdwProcessId);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr hWnd, System.Text.StringBuilder lpClassName, int nMaxCount);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
}

public static class AsyncSaver {
    private static List<Task> _tasks = new List<Task>();

    public static void SaveAndDispose(Bitmap bmp, string path) {
        Task t = Task.Run(() => {
            try {
                bmp.Save(path, ImageFormat.Png);
            }
            catch { }
            finally {
                bmp.Dispose();
            }
        });
        lock(_tasks) {
            _tasks.Add(t);
        }
    }

    public static void WaitAll() {
        Task[] tasksToWait;
        lock(_tasks) {
            tasksToWait = _tasks.ToArray();
        }
        Task.WaitAll(tasksToWait);
    }
}
"@

[Native]::SetProcessDPIAware() | Out-Null

$MouseEventLeftDown = 0x0002
$MouseEventLeftUp = 0x0004

# --- 路径与输出目录 ---
# Common.ps1 位于 artifacts/selftest/，截图/日志仍写回 artifacts/pic、artifacts/log。
# Common.ps1 现在在 selftest\shared\ 下：上两级是仓库根，再下一级才是 artifacts\
$ArtifactsDir = Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'artifacts'
$RepoRoot = Split-Path -Parent $ArtifactsDir
$BuildDir = Join-Path $RepoRoot 'build'
$ExecutablePath = Join-Path $BuildDir 'Debug\fusion_window.exe'

# 初始化输出目录
# 截图统一收进 artifacts\screenshots\<测试名>\，不再散落在 artifacts\pic。
$PicDir = Join-Path $ArtifactsDir 'pic\native_ui'
if (-not (Test-Path $PicDir)) { New-Item -ItemType Directory -Force -Path $PicDir | Out-Null }
$LogDir = Join-Path $ArtifactsDir 'log'

# 应用内探针：设置该环境变量后，输入框会把滚动几何按节流写入文件，供拖动断言读回。
$UiProbeDump = Join-Path $LogDir 'probe.txt'
if (-not (Test-Path $LogDir)) {
    New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
}
Remove-Item -LiteralPath $UiProbeDump -Force -ErrorAction SilentlyContinue
$env:FUSION_UI_TEST_DUMP = $UiProbeDump

if (-not (Test-Path $PicDir)) { New-Item -ItemType Directory -Path $PicDir | Out-Null }
if (-not (Test-Path $LogDir)) { New-Item -ItemType Directory -Path $LogDir | Out-Null }

$null = & cmake --build $BuildDir --config Debug
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE."
}

# --- 延迟表（改这里就能整体/分档砍延迟；数值与原脚本完全一致）---
$script:Delays = [ordered]@{
    TextCharMs         = 22    # Send-Text 单字符间隔
    KeyTapMs           = 35    # IME 取消键、拖拽步进
    KeyPressMs         = 40    # 普通按键、IME 开关组合键
    KeyChordMs         = 45    # 组合键每步、快速连点
    KeyTextMs          = 55    # Send-KeyText 单字符间隔
    DragStartMs        = 60    # 拖拽按下、空格/回车、滚动条轮询
    TextCharLongMs     = 70    # 物理文本单字符、拖拽中移动
    ShortSettleMs      = 80    # 截图/探针后短等待、剪贴板读重试
    MediumSettleMs     = 90    # 剪贴板写重试、SendKeys、IME 键后
    AfterCaretClickMs  = 100   # 光标点击后、启动轮询、点击前移动
    KeyGapMs           = 110   # 撤销/重做按键间隔
    AfterClickMs       = 120   # 通用点击/动作后等待、鼠标移动
    RetryGapMs         = 130   # 连续两次撤销/重试
    HoverMoveMs        = 140   # 悬停移动、探针轮询、拖拽结束
    MenuSwitchMs       = 150   # 菜单切换、卡片滚动等待
    ClickSettleMs      = 160   # 输入框点击、组合框动画
    ComposeToggleMs    = 170   # 合成输入法开关切换
    TextSettleMs       = 180   # 文本输入后、菜单移动/点击、IME 激活
    StepSettleMs       = 200   # 批量填充、窗口恢复、合成重试
    CaptureSettleMs    = 220   # 截图前稳定、菜单悬停切换
    LongSettleMs       = 300   # 前台化后、进程关闭、合成上屏
    DragStopCheckMs    = 320   # 拖拽松手后的停止检查
    ImeActivateMs      = 350   # 微软拼音 profile 激活
    ComboOpenMs        = 420   # 组合框展开动画
    FadeRetryMs        = 900   # 淡出失败重拍
    FadeOutMs          = 1150  # 卡片滚动条淡出窗口
}

# --- 轮询超时表（毫秒；LaunchAttempts 是启动轮询次数，不是毫秒）---
$script:Timeouts = [ordered]@{
    UiProbeSettledMs     = 1600
    UiScrollbarStateMs   = 1600
    InputScrollbarWaitMs = 1200
    BulkFillMs          = 2000
    ProcessExitMs        = 5000
    LaunchAttempts       = 50
}

# 全局延迟倍率：入口 -DelayScale 覆盖，默认 1.0 与改造前完全一致。
$script:DelayScale = 1.0
# 入口 -LegacyTyping 覆盖；默认 OFF，快路径生效。
$script:LegacyTyping = $false
# 多行文本是否已由 Set-MultilineContentOnce 铺好；Reset-InputContent 会清掉。
$script:multilineContentReady = $false

# @brief 按延迟表键取值并应用全局延迟倍率
function Get-DelayMs([string]$key) {
    if (-not $script:Delays.Contains($key)) {
        throw "Unknown delay key: $key"
    }
    return [int][Math]::Round([double]$script:Delays[$key] * $script:DelayScale)
}

# @brief 把毫秒数乘以全局延迟倍率
function Get-ScaledMs([int]$milliseconds) {
    return [int][Math]::Round($milliseconds * $script:DelayScale)
}

# --- 结果收集结构 ---
# 自检 JSON 的键顺序与原脚本 $result 对象逐项一致，Screenshots 由入口最后填。
$script:ResultKeys = @(
    'PreviewButtonsExercised'
    'SelectionControlsExercised'
    'LayoutFamilyExercised'
    'LayoutAlignmentScreenshotCaptured'
    'MenuToggleExercised'
    'MenuHoverSwitchExercised'
    'DirtyRenderScreenshotsCaptured'
    'SingleInputCopyInitial'
    'SingleInputReplaceAndCopy'
    'SingleInputClipboardExercised'
    'SingleInputCaretVisible'
    'MultiInputCaretVisible'
    'MultiInputArrowUpOneLine'
    'MultiInputArrowDownOneLine'
    'ImeCandidateScreenshotCaptured'
    'ImeBlurScreenshotCaptured'
    'MultiInputChineseBulkScreenshotCaptured'
    'MultiInputChineseSelectionScreenshotCaptured'
    'MultiInputChineseSelectionLatencyMs'
    'SliderExercised'
    'ScrollbarsExercised'
    'InputScrollbarsExercised'
    'InputScrollbarDragDetail'
    'InputUndoRedoExercised'
    'InputUndoRedoDetail'
    'InputPageKeysExercised'
    'InputPageKeyDetail'
    'InputCompositionUndoExercised'
    'InputCompositionUndoDetail'
    'InputSelectionScrollExercised'
    'InputSelectionScrollDetail'
    'InputDragAutoScrollExercised'
    'InputDragAutoScrollDetail'
    'CardScrollbarsHoverExercised'
    'CardScrollbarsFadeOutExercised'
    'LeftCardScrollbarFadeDelta'
    'RightCardScrollbarFadeDelta'
    'ComboBoxPopupExercised'
    'ComboBoxPopupVisualDelta'
    'KnobExercised'
    'ExpandCollapseExercised'
    'ProcessAliveAfterUiOps'
    'ProcessClosedAfterSelftest'
    'Screenshots'
)

# @brief 按固定键顺序组装自检结果对象
function New-SelftestResult([hashtable]$Values) {
    $ordered = [ordered]@{}
    foreach ($key in $script:ResultKeys) {
        $ordered[$key] = $Values[$key]
    }
    return [pscustomobject]$ordered
}


# @brief 按进程号查找该进程的可见 GUI 主窗口句柄
function Get-GuiWindowHandle {
    param([int]$ProcessId)
    
    $ConsoleClass = 'ConsoleWindowClass'
    $TerminalClass = 'CASCADIA_HOSTING_WINDOW_CLASS'
    
    $hWnd = [Native]::GetTopWindow([IntPtr]::Zero)
    while ($hWnd -ne [IntPtr]::Zero) {
        [uint32]$pidOut = 0
        [Native]::GetWindowThreadProcessId($hWnd, [ref]$pidOut) | Out-Null
        if ($pidOut -eq $ProcessId -and [Native]::IsWindowVisible($hWnd)) {
            $sb = New-Object System.Text.StringBuilder 256
            [Native]::GetClassName($hWnd, $sb, $sb.Capacity) | Out-Null
            $className = $sb.ToString()
            
            # 命中非控制台类的可见窗口即认为是目标 GUI 窗口
            if ($className -ne $ConsoleClass -and $className -ne $TerminalClass) {
                return $hWnd
            }
        }
        $hWnd = [Native]::GetWindow($hWnd, [Native]::GW_HWNDNEXT)
    }
    return [IntPtr]::Zero
}

# @brief 查找已运行的 fusion_window 主窗口进程
function Get-UiWindowProcess {
    return Get-Process fusion_window -ErrorAction SilentlyContinue | Where-Object { 
        (Get-GuiWindowHandle -ProcessId $_.Id) -ne [IntPtr]::Zero 
    } | Select-Object -First 1
}

# @brief 读取主窗口在屏幕上的矩形
function Get-Rect {
    $rect = New-Object RECT
    [Native]::GetWindowRect($hwnd, [ref]$rect) | Out-Null
    return $rect
}

# @brief 计算客户区相对窗口矩形的边界
function Get-ClientBoundsInWindow {
    $windowRect = Get-Rect
    $clientRect = New-Object RECT
    [Native]::GetClientRect($hwnd, [ref]$clientRect) | Out-Null

    $clientOrigin = New-Object POINT
    $clientOrigin.X = 0
    $clientOrigin.Y = 0
    [Native]::ClientToScreen($hwnd, [ref]$clientOrigin) | Out-Null

    $left = $clientOrigin.X - $windowRect.Left
    $top = $clientOrigin.Y - $windowRect.Top

    return [pscustomobject]@{
        Left = $left
        Top = $top
        Right = $left + $clientRect.Right
        Bottom = $top + $clientRect.Bottom
        Width = $clientRect.Right
        Height = $clientRect.Bottom
    }
}

# @brief 截图并按原命名异步保存到 pic 目录
function Save-Capture([string]$name, [switch]$useCopyFromScreen, [switch]$fullScreen) {
    $rect = if ($fullScreen) { [System.Windows.Forms.Screen]::PrimaryScreen.Bounds } else { Get-Rect }
    $width = $rect.Right - $rect.Left
    $height = $rect.Bottom - $rect.Top

    if ($width -le 0 -or $height -le 0) { return }

    $bitmap = New-Object System.Drawing.Bitmap $width, $height
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    if ($useCopyFromScreen) {
        $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size, [System.Drawing.CopyPixelOperation]::SourceCopy)
    } else {
        $hdc = $graphics.GetHdc()
        [Native]::PrintWindow($hwnd, $hdc, 2) | Out-Null
        $graphics.ReleaseHdc($hdc)
    }

    $graphics.Dispose()
    $path = Join-Path $PicDir $name
    [AsyncSaver]::SaveAndDispose($bitmap, $path)
}

# @brief 带重试读取剪贴板纯文本
function Read-ClipboardText([int]$retries = 6, [int]$delayMs = $script:Delays.ShortSettleMs) {
    for ($i = 0; $i -lt $retries; $i++) {
        Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
        try {
            return Get-Clipboard -Raw
        }
        catch {
        }
    }

    return ''
}

# @brief 带重试写入剪贴板文本
function Write-ClipboardText([string]$value, [int]$retries = 8, [int]$delayMs = $script:Delays.MediumSettleMs) {
    for ($i = 0; $i -lt $retries; $i++) {
        try {
            Set-Clipboard -Value $value
            return $true
        }
        catch {
            Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
        }
    }
    return $false
}

# @brief 读取应用探针文件最后一行的键值状态
function Read-UiProbeState {
    if (-not (Test-Path $UiProbeDump)) {
        return $null
    }
    $line = Get-Content -LiteralPath $UiProbeDump -ErrorAction SilentlyContinue | Select-Object -Last 1
    if (-not $line) {
        return $null
    }
    $entry = @{}
    foreach ($token in $line.Split(' ')) {
        $pair = $token.Split('=', 2)
        if ($pair.Count -eq 2) {
            $entry[$pair[0]] = $pair[1]
        }
    }
    return $entry
}

# @brief 只读枚举系统里已经安装的键盘布局 KLID（不加载、不激活）
function Get-InstalledKeyboardKlids {
    $installed = @()
    try {
        foreach ($language in [System.Windows.Forms.InputLanguage]::InstalledInputLanguages) {
            $handle = $language.Handle
            $klid = ('{0:X8}' -f (($handle.ToInt64()) -band 0xFFFF))
            if ($installed -notcontains $klid) {
                $installed += $klid
            }
        }
    }
    catch {
        return @()
    }
    return @($installed)
}

# @brief 只读读取目标窗口线程的键盘布局与当前拼音输入模式
# 只查询，不调用任何 R18 硬切换 API，也不改变输入状态。
function Get-ImeState {
    if (-not $hwnd -or $hwnd -eq [IntPtr]::Zero) {
        throw 'IME 状态读取失败: 目标窗口句柄为空'
    }

    [uint32]$processId = 0
    [uint32]$threadId = [Native]::GetWindowThreadProcessId($hwnd, [ref]$processId)
    if ($threadId -eq 0) {
        throw 'IME 状态读取失败: GetWindowThreadProcessId 返回 0'
    }

    $hkl = [Native]::GetKeyboardLayout($threadId)
    $klid = ('{0:X8}' -f (([int64]$hkl.ToInt64()) -band 0xFFFF))
    $layoutName = switch ($klid) {
        '00000804' { '中文(简体)' }
        '00000409' { '英语(美国)' }
        default { "未知($klid)" }
    }

    $pinyinMode = 'Unknown'
    $himc = [Native]::ImmGetContext($hwnd)
    if ($himc -ne [IntPtr]::Zero) {
        [uint32]$conversion = 0
        [uint32]$sentence = 0
        $readOk = $false
        try {
            $readOk = [Native]::ImmGetConversionStatus($himc, [ref]$conversion, [ref]$sentence)
        }
        finally {
            [void][Native]::ImmReleaseContext($hwnd, $himc)
        }
        if ($readOk) {
            if (($conversion -band [Native]::IME_CMODE_NATIVE) -ne 0) {
                $pinyinMode = 'Chinese'
            }
            else {
                $pinyinMode = 'English'
            }
        }
    }

    return [pscustomobject]@{
        Klid            = $klid
        LayoutName      = $layoutName
        IsChineseLayout = ($klid -eq '00000804')
        PinyinMode      = $pinyinMode
    }
}

# @brief 用户级 Alt+Shift 轻敲（只走 keybd_event，不做任何布局硬切换）
function Invoke-ImeAltShift {
    [Native]::keybd_event([byte][Native]::VK_MENU, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 20
    [Native]::keybd_event([byte][Native]::VK_SHIFT, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 20
    [Native]::keybd_event([byte][Native]::VK_SHIFT, 0, [Native]::KEYEVENTF_KEYUP, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 20
    [Native]::keybd_event([byte][Native]::VK_MENU, 0, [Native]::KEYEVENTF_KEYUP, [UIntPtr]::Zero)
}

# @brief 用户级 Shift 轻敲（微软拼音内部 中文输入 <-> 英文输入）
function Invoke-ImeShiftTap {
    [Native]::keybd_event([byte][Native]::VK_SHIFT, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 20
    [Native]::keybd_event([byte][Native]::VK_SHIFT, 0, [Native]::KEYEVENTF_KEYUP, [UIntPtr]::Zero)
}

# @brief 只通过 Alt+Shift / Shift 软切换键盘布局与拼音输入模式，切完只读复查
function Set-ImeState {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)]
        [bool]$ChineseLayout,

        [Parameter(Mandatory = $true)]
        [ValidateSet('Chinese', 'English')]
        [string]$PinyinMode,

        [int]$TimeoutMs = 3000
    )

    $targetKlid = if ($ChineseLayout) { '00000804' } else { '00000409' }
    $expectedLayout = if ($ChineseLayout) { '中文(简体)' } else { '英语(美国)' }

    # 只读检查：目标布局必须已经安装，不允许在这里新增/加载布局。
    $installed = Get-InstalledKeyboardKlids
    if ($installed -notcontains $targetKlid) {
        throw "布局切换失败: 系统未安装布局 $targetKlid ($expectedLayout)；已安装: $($installed -join ', ')"
    }

    [Native]::SetForegroundWindow($hwnd) | Out-Null
    $state = Get-ImeState

    if ($state.Klid -ne $targetKlid) {
        $deadline = (Get-Date).AddMilliseconds($TimeoutMs)
        $attempts = 0
        while ($state.Klid -ne $targetKlid -and (Get-Date) -lt $deadline) {
            if ($attempts -ge 8) { break }
            Invoke-ImeAltShift
            $attempts++
            Start-Sleep -Milliseconds 120
            $state = Get-ImeState
        }
        if ($state.Klid -ne $targetKlid) {
            throw "布局切换失败: 期望 $targetKlid ($expectedLayout)，实际 $($state.Klid) ($($state.LayoutName))"
        }
    }

    if ($state.PinyinMode -ne $PinyinMode) {
        if ($state.PinyinMode -eq 'Unknown') {
            # 本应用走 TSF，经典 IMM 上下文常取不到，此时拼音模式不可读。
            # 规则：只在"读到了且不符"时抛异常；读不到就如实标注 ModeUnverified，
            # 交给调用方的行为断言（候选窗/上屏文字）判定，绝不假装切换成功。
            #
            # 注意：这里**绝不发 Shift**。基线 demo 的 main.cpp 会把注入的 VK_SHIFT
            # 记进 g_InjectedShiftDown（main.cpp:1872/1886），并被用作字符输入判断；
            # 盲发 Shift 会污染后续所有键盘用例（实测就是从这里开始整片失败的）。
            Add-Member -InputObject $state -NotePropertyName ModeUnverified -NotePropertyValue $true -Force
            Add-Member -InputObject $state -NotePropertyName ModeRequested -NotePropertyValue $PinyinMode -Force
            return $state
        }
        $deadline = (Get-Date).AddMilliseconds($TimeoutMs)
        $attempts = 0
        while ($state.PinyinMode -ne $PinyinMode -and (Get-Date) -lt $deadline) {
            if ($attempts -ge 4) { break }
            Invoke-ImeShiftTap
            $attempts++
            Start-Sleep -Milliseconds 120
            $state = Get-ImeState
        }
        if ($state.PinyinMode -ne $PinyinMode) {
            throw "输入模式切换失败: 期望 $PinyinMode，实际 $($state.PinyinMode)"
        }
    }

    return $state
}

# @brief 轮询探针直到文本/光标/撤销状态稳定
function Read-UiProbeSettled([int]$timeoutMs = $script:Timeouts.UiProbeSettledMs) {
    # 一次动作会产生多帧（逐字符输入、闪烁重绘），必须等状态稳定下来再取值。
    # 只要检测到变化就返回，会读到中间帧，长度断言因此全错。
    $deadline = (Get-Date).AddMilliseconds($timeoutMs)
    $prev = Read-UiProbeState
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds (Get-DelayMs 'HoverMoveMs')
        $cur = Read-UiProbeState
        if ($cur -and $prev -and ($cur['text'] -eq $prev['text']) -and
            ($cur['caret'] -eq $prev['caret']) -and ($cur['undo'] -eq $prev['undo'])) {
            return $cur
        }
        $prev = $cur
    }
    return $prev
}

# @brief 轮询探针直到滚动条几何稳定且可见
function Wait-UiScrollbarState([int]$timeoutMs = $script:Timeouts.UiScrollbarStateMs) {
    # 悬停态是走命令队列到渲染线程才生效的，紧接着读探针会读到"悬停前"的几何，
    # 按下去正好落在滑杆外面。这里轮询到两帧探针完全一致（且滚动条可见）再返回。
    $deadline = (Get-Date).AddMilliseconds($timeoutMs)
    $prev = Read-UiProbeState
    $stableRounds = 0
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds (Get-DelayMs 'DragStartMs')
        $cur = Read-UiProbeState
        if ($cur -and $prev) {
            $same = ($cur['track'] -eq $prev['track']) -and
                    ($cur['thumb'] -eq $prev['thumb']) -and
                    ($cur['showV'] -eq $prev['showV']) -and
                    ($cur['text'] -eq $prev['text'])
            if ($same) {
                $stableRounds++
                if ($stableRounds -ge 1 -and $cur['showV'] -eq '1') {
                    return $cur
                }
            }
            else {
                $stableRounds = 0
            }
        }
        $prev = $cur
    }
    return $prev
}

# @brief 在截图中按列扫描判断光标是否可见
function Test-CaretVisible([string]$imagePath, [int]$expectedX, [int]$topY, [int]$bottomY, [int]$searchRadius = 18, [int]$brightnessThreshold = 140, [int]$minDarkPixels = 12) {
    if (-not (Test-Path $imagePath)) {
        return $false
    }

    $bitmap = [System.Drawing.Bitmap]::FromFile($imagePath)
    try {
        $scanTop = [Math]::Max(0, $topY)
        $scanBottom = [Math]::Min($bitmap.Height - 1, $bottomY)
        for ($offset = -$searchRadius; $offset -le $searchRadius; $offset++) {
            $x = [Math]::Max(0, [Math]::Min($bitmap.Width - 1, $expectedX + $offset))
            $darkCount = 0
            for ($y = $scanTop; $y -le $scanBottom; $y++) {
                $pixel = $bitmap.GetPixel($x, $y)
                $brightness = ($pixel.R + $pixel.G + $pixel.B) / 3
                if ($brightness -lt $brightnessThreshold) {
                    $darkCount++
                }
            }
            if ($darkCount -ge $minDarkPixels) {
                return $true
            }
        }
        return $false
    }
    finally {
        $bitmap.Dispose()
    }
}

# @brief 采样两张截图指定区域的平均像素差
function Measure-ImageRectDifference([string]$imagePathA, [string]$imagePathB, [int]$left, [int]$top, [int]$right, [int]$bottom, [int]$sampleStep = 4) {
    if (-not (Test-Path $imagePathA) -or -not (Test-Path $imagePathB)) {
        return 0.0
    }

    $bitmapA = [System.Drawing.Bitmap]::FromFile($imagePathA)
    $bitmapB = [System.Drawing.Bitmap]::FromFile($imagePathB)
    try {
        $scanLeft = [Math]::Max(0, $left)
        $scanTop = [Math]::Max(0, $top)
        $scanRight = [Math]::Min([Math]::Min($bitmapA.Width, $bitmapB.Width) - 1, $right)
        $scanBottom = [Math]::Min([Math]::Min($bitmapA.Height, $bitmapB.Height) - 1, $bottom)
        if ($scanRight -le $scanLeft -or $scanBottom -le $scanTop) {
            return 0.0
        }

        $totalDifference = 0.0
        $sampleCount = 0
        for ($y = $scanTop; $y -le $scanBottom; $y += $sampleStep) {
            for ($x = $scanLeft; $x -le $scanRight; $x += $sampleStep) {
                $pixelA = $bitmapA.GetPixel($x, $y)
                $pixelB = $bitmapB.GetPixel($x, $y)
                $totalDifference += ([Math]::Abs($pixelA.R - $pixelB.R) + [Math]::Abs($pixelA.G - $pixelB.G) + [Math]::Abs($pixelA.B - $pixelB.B)) / 3.0
                $sampleCount++
            }
        }

        if ($sampleCount -eq 0) {
            return 0.0
        }

        return $totalDifference / $sampleCount
    }
    finally {
        $bitmapA.Dispose()
        $bitmapB.Dispose()
    }
}

# @brief 按拖动起点终点估算纵向滚动偏移
function Get-VerticalScrollbarOffsetAfterDrag([double]$viewportTop, [double]$viewportBottom, [double]$contentExtent, [double]$startY, [double]$endY) {
    $viewportExtent = [Math]::Max(1.0, $viewportBottom - $viewportTop)
    $maxOffset = [Math]::Max(0.0, $contentExtent - $viewportExtent)
    if ($maxOffset -le 0.5) {
        return 0.0
    }

    $trackTop = $viewportTop + 10.0
    $trackBottom = $viewportBottom - 10.0
    $trackExtent = [Math]::Max(1.0, $trackBottom - $trackTop)
    $thumbExtent = [Math]::Max(24.0, $trackExtent * ($viewportExtent / [Math]::Max($contentExtent, $viewportExtent)))
    $usableExtent = [Math]::Max(1.0, ($trackBottom - $trackTop) - $thumbExtent)
    $thumbStart = [Math]::Min($trackBottom - $thumbExtent, [Math]::Max($trackTop, $startY - ($thumbExtent * 0.5)))
    $offsetAfterClick = (($thumbStart - $trackTop) / $usableExtent) * $maxOffset
    $dragRatio = ($endY - $startY) / $usableExtent
    return [Math]::Max(0.0, [Math]::Min($maxOffset, $offsetAfterClick + ($dragRatio * $maxOffset)))
}

# @brief 把未滚动坐标换算成滚动后的客户区 Y
function Get-ScrolledClientY([int]$baseY, [double]$scrollOffset) {
    return [int][Math]::Round($baseY - $scrollOffset)
}

# @brief 把客户区坐标转换成屏幕坐标
function Get-ScreenPoint([int]$clientX, [int]$clientY) {
    $point = New-Object POINT
    $point.X = $clientX
    $point.Y = $clientY
    [Native]::ClientToScreen($hwnd, [ref]$point) | Out-Null
    return $point
}

# @brief 把客户区坐标夹到客户区范围内
function Clamp-ClientPoint([int]$clientX, [int]$clientY) {
    $clientRect = New-Object RECT
    [Native]::GetClientRect($hwnd, [ref]$clientRect) | Out-Null
    $x = [Math]::Max(0, [Math]::Min([Math]::Max(0, $clientRect.Right - 1), $clientX))
    $y = [Math]::Max(0, [Math]::Min([Math]::Max(0, $clientRect.Bottom - 1), $clientY))
    return [pscustomobject]@{ X = $x; Y = $y }
}

# @brief 按 Win32 规则打包鼠标消息的 lParam
function New-MouseLParam([int]$x, [int]$y) {
    return [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
}

# @brief 向窗口发送带客户区坐标的鼠标消息
function Send-ClientMouse([uint32]$message, [int]$clientX, [int]$clientY, [int]$wParam = 0) {
    $pt = Clamp-ClientPoint $clientX $clientY
    [Native]::SendMessageW($hwnd, $message, [IntPtr]$wParam, (New-MouseLParam $pt.X $pt.Y)) | Out-Null
}

# @brief 向窗口发送带屏幕坐标的滚轮消息
function Send-ClientWheel([int]$clientX, [int]$clientY, [int]$notches) {
    # WM_MOUSEWHEEL 的 lParam 是屏幕坐标，wParam 高字是有符号滚动量（正数向上）。
    $screenPoint = Get-ScreenPoint $clientX $clientY
    $delta = 120 * $notches
    $wheelParam = [IntPtr](($delta -shl 16) -band 0xFFFF0000)
    [Native]::SendMessageW($hwnd, [Native]::WM_MOUSEWHEEL, $wheelParam, (New-MouseLParam $screenPoint.X $screenPoint.Y)) | Out-Null
}

# @brief 向窗口发送 WM_KEYDOWN
function Send-KeyDown([int]$virtualKey) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null
    [Native]::SendMessageW($hwnd, [Native]::WM_KEYDOWN, [IntPtr]$virtualKey, [IntPtr]::Zero) | Out-Null
}

# @brief 用 keybd_event 发送物理按键按下
function Send-PhysicalKeyDown([int]$virtualKey) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null
    [Native]::keybd_event([byte]$virtualKey, 0, 0, [UIntPtr]::Zero)
}

# @brief 用 keybd_event 发送物理按键抬起
function Send-PhysicalKeyUp([int]$virtualKey) {
    [Native]::keybd_event([byte]$virtualKey, 0, [Native]::KEYEVENTF_KEYUP, [UIntPtr]::Zero)
}

# @brief 发送一次物理按键按下与抬起
function Send-PhysicalKeyPress([int]$virtualKey, [int]$delayMs = $script:Delays.KeyPressMs) {
    Send-PhysicalKeyDown $virtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    Send-PhysicalKeyUp $virtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
}

# @brief 发送带修饰键的物理组合键
function Send-PhysicalKeyChord([int]$modifierVirtualKey, [int]$virtualKey, [int]$delayMs = $script:Delays.KeyChordMs) {
    Send-PhysicalKeyDown $modifierVirtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    Send-PhysicalKeyDown $virtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    Send-PhysicalKeyUp $virtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    Send-PhysicalKeyUp $modifierVirtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
}

# @brief 用物理按键逐字符输入文本
function Send-PhysicalText([string]$text, [int]$delayMs = $script:Delays.TextCharLongMs) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null
    foreach ($ch in $text.ToCharArray()) {
        $vkInfo = [Native]::VkKeyScanW($ch)
        if ($vkInfo -lt 0) {
            continue
        }
        $virtualKey = $vkInfo -band 0xFF
        $shiftState = ($vkInfo -shr 8) -band 0xFF
        if (($shiftState -band 1) -ne 0) { Send-PhysicalKeyDown ([Native]::VK_SHIFT) }
        if (($shiftState -band 2) -ne 0) { Send-PhysicalKeyDown ([Native]::VK_CONTROL) }
        if (($shiftState -band 4) -ne 0) { Send-PhysicalKeyDown ([Native]::VK_MENU) }
        Send-PhysicalKeyDown $virtualKey
        Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
        Send-PhysicalKeyUp $virtualKey
        if (($shiftState -band 4) -ne 0) { Send-PhysicalKeyUp ([Native]::VK_MENU) }
        if (($shiftState -band 2) -ne 0) { Send-PhysicalKeyUp ([Native]::VK_CONTROL) }
        if (($shiftState -band 1) -ne 0) { Send-PhysicalKeyUp ([Native]::VK_SHIFT) }
        Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    }
}

# @brief 向窗口发送 WM_KEYUP
function Send-KeyUp([int]$virtualKey) {
    [Native]::SendMessageW($hwnd, [Native]::WM_KEYUP, [IntPtr]$virtualKey, [IntPtr]::Zero) | Out-Null
}

# @brief 发送一次窗口按键按下与抬起
function Send-KeyPress([int]$virtualKey, [int]$delayMs = $script:Delays.KeyPressMs) {
    Send-KeyDown $virtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    Send-KeyUp $virtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
}

# @brief 发送带修饰键的窗口组合键
function Send-KeyChord([int]$modifierVirtualKey, [int]$virtualKey, [int]$delayMs = $script:Delays.KeyChordMs) {
    Send-KeyDown $modifierVirtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    Send-KeyDown $virtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    Send-KeyUp $virtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    Send-KeyUp $modifierVirtualKey
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
}

# @brief 用窗口按键逐字符输入文本
function Send-KeyText([string]$text, [int]$delayMs = $script:Delays.KeyTextMs) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null
    foreach ($ch in $text.ToCharArray()) {
        $vkInfo = [Native]::VkKeyScanW($ch)
        if ($vkInfo -lt 0) {
            continue
        }
        $virtualKey = $vkInfo -band 0xFF
        $shiftState = ($vkInfo -shr 8) -band 0xFF
        if (($shiftState -band 1) -ne 0) { Send-KeyDown ([Native]::VK_SHIFT) }
        if (($shiftState -band 2) -ne 0) { Send-KeyDown ([Native]::VK_CONTROL) }
        if (($shiftState -band 4) -ne 0) { Send-KeyDown ([Native]::VK_MENU) }
        Send-KeyPress $virtualKey $delayMs
        if (($shiftState -band 4) -ne 0) { Send-KeyUp ([Native]::VK_MENU) }
        if (($shiftState -band 2) -ne 0) { Send-KeyUp ([Native]::VK_CONTROL) }
        if (($shiftState -band 1) -ne 0) { Send-KeyUp ([Native]::VK_SHIFT) }
        Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    }
}

# @brief 用 WM_CHAR 逐字符输入文本
function Send-Text([string]$text, [int]$delayMs = $script:Delays.TextCharMs) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null
    foreach ($ch in $text.ToCharArray()) {
        [Native]::SendMessageW($hwnd, [Native]::WM_CHAR, [IntPtr][int][char]$ch, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
    }
}

# @brief 一次连续投递整段文本并轮询字符总数，超时回退逐字符
function Send-TextBulk([string]$text, [int]$expectTotal = -1) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null

    $readTotal = {
        $state = Read-UiProbeState
        if (-not $state) { return -1 }
        if ($state.ContainsKey('total')) { return [int]$state['total'] }
        if ($state.ContainsKey('text')) { return [int]$state['text'] }
        return -1
    }

    if ($expectTotal -lt 0) {
        $before = & $readTotal
        $expectTotal = ([Math]::Max(0, $before)) + $text.Length
    }

    if ($script:LegacyTyping) {
        # 对比用慢路径：完全按原脚本逐字符带睡眠投递。
        Send-Text $text
        $deadline = (Get-Date).AddMilliseconds($script:Timeouts.BulkFillMs)
        while ((Get-Date) -lt $deadline) {
            if ((& $readTotal) -eq $expectTotal) { return $true }
            Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
        }
        return $false
    }

    # 快路径：一次性把整段 WM_CHAR 投递到窗口，不再每字符睡眠。
    foreach ($ch in $text.ToCharArray()) {
        [Native]::SendMessageW($hwnd, [Native]::WM_CHAR, [IntPtr][int][char]$ch, [IntPtr]::Zero) | Out-Null
    }

    $deadline = (Get-Date).AddMilliseconds($script:Timeouts.BulkFillMs)
    while ((Get-Date) -lt $deadline) {
        if ((& $readTotal) -eq $expectTotal) { return $true }
        Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
    }

    # 快路径超时：回退到原逐字符路径，再给一轮同样的等待窗口。
    Send-Text $text
    $deadline = (Get-Date).AddMilliseconds($script:Timeouts.BulkFillMs)
    while ((Get-Date) -lt $deadline) {
        if ((& $readTotal) -eq $expectTotal) { return $true }
        Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
    }
    # 打字失败必须让当前用例直接失败，不许静默返回 false 让后面的断言全落空。
    throw ("打字注入失败：期望 total=$expectTotal，实际 total=$(& $readTotal)，" +
           "文本长度=$($text.Length)，前台 hwnd=$([Native]::GetForegroundWindow())，目标 hwnd=$hwnd")
}

# @brief 用一次批量注入把多行文本铺进多行输入框，并校验字符总数；已铺好则直接返回
function Set-MultilineContentOnce {
    if ($script:multilineContentReady) {
        return $true
    }

    $text = ($script:multiLines -join [string][char]13)
    $expectTotal = $text.Length
    if (-not (Send-TextBulk $text $expectTotal)) {
        return $false
    }

    $state = Read-UiProbeState
    $total = -1
    if ($state) {
        if ($state.ContainsKey('total')) { $total = [int]$state['total'] }
        elseif ($state.ContainsKey('text')) { $total = [int]$state['text'] }
    }
    if ($total -ne $expectTotal) {
        return $false
    }

    $script:multilineContentReady = $true
    return $true
}

# @brief 一次性清空单行与多行输入框（全选+Delete）
function Reset-InputContent {
    foreach ($point in @(
        @($singleInputX, $singleInputY),
        @($multiInputX, $multiInputY)
    )) {
        [Native]::SetForegroundWindow($hwnd) | Out-Null
        Send-ClientMouse ([Native]::WM_MOUSEMOVE) $point[0] $point[1]
        Send-ClientMouse ([Native]::WM_LBUTTONDOWN) $point[0] $point[1] 1
        Send-ClientMouse ([Native]::WM_LBUTTONUP) $point[0] $point[1] 0
        Start-Sleep -Milliseconds (Get-DelayMs 'KeyTapMs')

        Send-KeyDown ([Native]::VK_CONTROL)
        Send-KeyDown ([Native]::VK_A)
        Send-KeyUp ([Native]::VK_A)
        Send-KeyUp ([Native]::VK_CONTROL)
        Send-KeyDown ([Native]::VK_DELETE)
        Send-KeyUp ([Native]::VK_DELETE)
    }
    Start-Sleep -Milliseconds (Get-DelayMs 'KeyGapMs')
    $script:multilineContentReady = $false
}

# @brief 向窗口发送回车字符
function Send-Enter([int]$delayMs = $script:Delays.KeyPressMs) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null
    [Native]::SendMessageW($hwnd, [Native]::WM_CHAR, [IntPtr][Native]::VK_RETURN, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
}

# @brief 用 SendKeys 发送系统按键序列
function Send-SystemKeys([string]$keys, [int]$delayMs = $script:Delays.MediumSettleMs) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null
    [System.Windows.Forms.SendKeys]::SendWait($keys)
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
}

# @brief 移动真实鼠标到屏幕坐标并等待
function Move-MouseScreen([int]$screenX, [int]$screenY, [int]$delayMs = $script:Delays.AfterClickMs) {
    [Native]::SetCursorPos($screenX, $screenY) | Out-Null
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
}

# @brief 在屏幕坐标处真实左键单击
function Click-ScreenLeft([int]$screenX, [int]$screenY, [int]$delayMs = $script:Delays.HoverMoveMs) {
    Move-MouseScreen $screenX $screenY $script:Delays.AfterCaretClickMs
    [Native]::mouse_event($MouseEventLeftDown, 0, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds (Get-DelayMs 'KeyChordMs')
    [Native]::mouse_event($MouseEventLeftUp, 0, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds (Get-ScaledMs $delayMs)
}

# @brief 在客户区坐标处发送左键单击消息
function Click-Client([int]$clientX, [int]$clientY) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null
    Send-ClientMouse ([Native]::WM_MOUSEMOVE) $clientX $clientY
    Start-Sleep -Milliseconds (Get-DelayMs 'ShortSettleMs')
    Send-ClientMouse ([Native]::WM_LBUTTONDOWN) $clientX $clientY 1
    Send-ClientMouse ([Native]::WM_LBUTTONUP) $clientX $clientY 0
    Start-Sleep -Milliseconds (Get-DelayMs 'AfterClickMs')
}

# @brief 在客户区按下并分步拖动到终点
function Drag-Client([int]$startX, [int]$startY, [int]$endX, [int]$endY, [int]$steps = 8) {
    [Native]::SetForegroundWindow($hwnd) | Out-Null
    $startPoint = Clamp-ClientPoint $startX $startY
    $endPoint = Clamp-ClientPoint $endX $endY
    Send-ClientMouse ([Native]::WM_MOUSEMOVE) $startPoint.X $startPoint.Y
    Start-Sleep -Milliseconds (Get-DelayMs 'DragStartMs')
    Send-ClientMouse ([Native]::WM_LBUTTONDOWN) $startPoint.X $startPoint.Y 1
    for ($i = 1; $i -le $steps; $i++) {
        $x = [int][Math]::Round($startPoint.X + (($endPoint.X - $startPoint.X) * $i / $steps))
        $y = [int][Math]::Round($startPoint.Y + (($endPoint.Y - $startPoint.Y) * $i / $steps))
        Send-ClientMouse ([Native]::WM_MOUSEMOVE) $x $y 1
        Start-Sleep -Milliseconds (Get-DelayMs 'KeyTapMs')
    }
    Send-ClientMouse ([Native]::WM_LBUTTONUP) $endPoint.X $endPoint.Y 0
    Start-Sleep -Milliseconds (Get-DelayMs 'HoverMoveMs')
}

# @brief 把逻辑像素换算成当前 DPI 的物理像素
function Scale-Logical([double]$value) {
    return [int][Math]::Round($value * $dpiScale)
}

# @brief 按菜单文字测量菜单项像素宽度
function Measure-MenuWidth([string]$text) {
    $bitmap = New-Object System.Drawing.Bitmap 1, 1
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $font = New-Object System.Drawing.Font('Microsoft YaHei UI', (14.0 * $dpiScale), [System.Drawing.FontStyle]::Regular, [System.Drawing.GraphicsUnit]::Pixel)
    try {
        $size = $graphics.MeasureString($text, $font, 4096, [System.Drawing.StringFormat]::GenericTypographic)
        return [int][Math]::Ceiling($size.Width + (Scale-Logical 20))
    }
    finally {
        $font.Dispose()
        $graphics.Dispose()
        $bitmap.Dispose()
    }
}

# @brief 计算当前窗口下全部控件坐标与菜单中心点
function Initialize-UiLayout {
    $dpi = [Native]::GetDpiForWindow($hwnd)
    if ($dpi -le 0) {
        $dpi = 96
    }
    $dpiScale = $dpi / 96.0

    $clientBounds = Get-ClientBoundsInWindow
    $clientWidth = $clientBounds.Width
    $panelWidth = (Scale-Logical 200)
    $captionHeight = (Scale-Logical 32)
    $outerMargin = (Scale-Logical 24)
    $stackPadding = (Scale-Logical 24)
    $stackGap = (Scale-Logical 8)
    $interCardGap = (Scale-Logical 24)
    $minNarrowCardWidth = (Scale-Logical 300)
    $maxNarrowCardWidth = (Scale-Logical 344)
    $twoColumnThreshold = (Scale-Logical 728)

    $availableWidth = $clientWidth - $panelWidth - (Scale-Logical 48)
    $twoColumn = $availableWidth -ge (Scale-Logical 420)
    if ($twoColumn) {
        $cardWidth = [int][Math]::Round([Math]::Min($maxNarrowCardWidth, [Math]::Max((Scale-Logical 260), (($availableWidth - $interCardGap) / 2.0))))
        $leftCardLeft = $panelWidth + $outerMargin
        $rightCardLeft = $leftCardLeft + $cardWidth + $interCardGap
    }
    else {
        $cardWidth = [Math]::Min($maxNarrowCardWidth, [Math]::Max($minNarrowCardWidth, $availableWidth))
        $rightCardLeft = $clientWidth - $cardWidth - $outerMargin
        $leftCardLeft = $rightCardLeft
    }
    $rightCardTop = $captionHeight + $outerMargin
    $leftCardTop = $rightCardTop
    $cardBottom = $clientBounds.Height - $outerMargin

    $leftControlLeft = $leftCardLeft + $stackPadding
    $leftControlWidth = $cardWidth - ($stackPadding * 2)

    $controlLeft = $rightCardLeft + $stackPadding
    $controlWidth = $cardWidth - ($stackPadding * 2)

    $titleTop = $leftCardTop + $stackPadding
    $titleHeight = (Scale-Logical 34)
    $subtitleTop = $titleTop + $titleHeight + $stackGap
    $subtitleHeight = (Scale-Logical 32)
    $previewTop = $subtitleTop + $subtitleHeight + $stackGap
    $previewHeight = (Scale-Logical 110)
    $previewButtonTop = $previewTop + $previewHeight + $stackGap
    $previewButtonHeight = (Scale-Logical 46)
    $resetButtonTop = $previewButtonTop + $previewButtonHeight + $stackGap
    $controlHeight = (Scale-Logical 36)
    $checkboxTop = $resetButtonTop + $controlHeight + $stackGap
    $radio0Top = $checkboxTop + $controlHeight + $stackGap
    $radio1Top = $radio0Top + $controlHeight + $stackGap
    $radio2Top = $radio1Top + $controlHeight + $stackGap
    $sliderTop = $radio2Top + $controlHeight + $stackGap
    $sliderHeight = (Scale-Logical 40)
    $progressTop = $sliderTop + $sliderHeight + $stackGap
    $progressHeight = (Scale-Logical 40)

    $singleBoundsTop = $rightCardTop + $stackPadding
    $singleBoundsHeight = (Scale-Logical 60)
    $multiBoundsTop = $singleBoundsTop + $singleBoundsHeight + $stackGap
    $multiBoundsHeight = (Scale-Logical 118)
    $listBoundsTop = $multiBoundsTop + $multiBoundsHeight + $stackGap
    $listBoundsHeight = (Scale-Logical 142)
    $comboBoundsTop = $listBoundsTop + $listBoundsHeight + $stackGap
    $comboBoundsHeight = (Scale-Logical 38)
    $chipStripTop = $comboBoundsTop + $comboBoundsHeight + $stackGap
    $chipStripHeight = (Scale-Logical 76)
    $knobTop = $chipStripTop + $chipStripHeight + $stackGap
    $knobHeight = (Scale-Logical 136)
    $noteTop = $knobTop + $knobHeight + $stackGap
    $noteHeight = (Scale-Logical 84)

    $singleInputX = $controlLeft + [int][Math]::Round($controlWidth * 0.25)
    $singleInputY = $singleBoundsTop + (Scale-Logical 36)
    $singleSelectStartX = $controlLeft + $controlWidth - (Scale-Logical 24)
    $singleSelectEndX = $controlLeft + (Scale-Logical 16)
    $singleScrollStartX = $controlLeft + (Scale-Logical 36)
    $singleScrollEndX = $controlLeft + $controlWidth - (Scale-Logical 42)
    $singleScrollY = $singleBoundsTop + $singleBoundsHeight - (Scale-Logical 6)
    $multiInputX = $controlLeft + (Scale-Logical 24)
    $multiInputY = $multiBoundsTop + (Scale-Logical 44)
    $multiLinePitch = (Scale-Logical 16)
    $multiLineStartX = $controlLeft + (Scale-Logical 16)
    $multiLine1Y = $multiBoundsTop + (Scale-Logical 44)
    $multiSelectStartX = $controlLeft + $controlWidth - (Scale-Logical 20)
    $multiSelectEndX = $controlLeft + (Scale-Logical 14)
    $multiSelectY = $multiBoundsTop + (Scale-Logical 48)
    $multiScrollX = $controlLeft + $controlWidth - (Scale-Logical 6)
    $multiScrollStartY = $multiBoundsTop + (Scale-Logical 38)
    $multiScrollEndY = $multiBoundsTop + $multiBoundsHeight - (Scale-Logical 18)
    $listBoxX = $controlLeft + (Scale-Logical 24)
    $listBoxY = $listBoundsTop + (Scale-Logical 20)
    $listScrollX = $controlLeft + $controlWidth - (Scale-Logical 10)
    $listScrollStartY = $listBoundsTop + (Scale-Logical 30)
    $listScrollEndY = $listBoundsTop + $listBoundsHeight - (Scale-Logical 30)
    $comboX = $controlLeft + [int][Math]::Round($controlWidth * 0.5)
    $comboY = $comboBoundsTop + [int][Math]::Round($comboBoundsHeight * 0.5)
    $comboPopupTop = $comboBoundsTop + $comboBoundsHeight + (Scale-Logical 6)
    $comboPopupRowHeight = (Scale-Logical 28)
    $comboPopupHoverY = $comboPopupTop + (Scale-Logical 6) + [int][Math]::Round($comboPopupRowHeight * 1.5)
    $comboPopupSelectY = $comboPopupTop + (Scale-Logical 6) + [int][Math]::Round($comboPopupRowHeight * 3.5)
    $comboPopupScrollX = $controlLeft + $controlWidth - (Scale-Logical 10)
    $comboPopupScrollStartY = $comboPopupTop + (Scale-Logical 18)
    $comboPopupScrollEndY = $comboPopupTop + (Scale-Logical 134)
    $chipStripStartX = $controlLeft + (Scale-Logical 28)
    $chipStripEndX = $controlLeft + $controlWidth - (Scale-Logical 40)
    $chipStripY = $chipStripTop + $chipStripHeight - (Scale-Logical 10)
    $noteX = $controlLeft + [int][Math]::Round($controlWidth * 0.5)
    $noteY = $noteTop + (Scale-Logical 14)

    $previewButtonX = $leftControlLeft + [int][Math]::Round($leftControlWidth * 0.5)
    $previewButtonY = $previewButtonTop + [int][Math]::Round($previewButtonHeight * 0.5)
    $leftCardScrollX = $leftCardLeft + $cardWidth - (Scale-Logical 8)
    $leftCardScrollStartY = $leftCardTop + (Scale-Logical 92)
    $leftCardScrollEndY = $cardBottom - (Scale-Logical 92)
    $rightCardScrollX = $rightCardLeft + $cardWidth - (Scale-Logical 8)
    $rightCardScrollStartY = $rightCardTop + (Scale-Logical 92)
    $rightCardScrollEndY = $cardBottom - (Scale-Logical 92)
    $cardHoverExitX = Scale-Logical 24
    $cardHoverExitY = Scale-Logical 24
    $leftCardScrollbarDiffLeft = $clientBounds.Left + $leftCardLeft + $cardWidth - (Scale-Logical 20)
    $leftCardScrollbarDiffTop = $clientBounds.Top + $leftCardTop + (Scale-Logical 24)
    $leftCardScrollbarDiffRight = $clientBounds.Left + $leftCardLeft + $cardWidth - (Scale-Logical 2)
    $leftCardScrollbarDiffBottom = $clientBounds.Top + $cardBottom - (Scale-Logical 24)
    $rightCardScrollbarDiffLeft = $clientBounds.Left + $rightCardLeft + $cardWidth - (Scale-Logical 20)
    $rightCardScrollbarDiffTop = $clientBounds.Top + $rightCardTop + (Scale-Logical 24)
    $rightCardScrollbarDiffRight = $clientBounds.Left + $rightCardLeft + $cardWidth - (Scale-Logical 2)
    $rightCardScrollbarDiffBottom = $clientBounds.Top + $cardBottom - (Scale-Logical 24)
    $rightCardContentHeight = ($noteTop + $noteHeight + $stackPadding) - $rightCardTop
    $rightCardViewportTop = $rightCardTop + 2
    $rightCardViewportBottom = $cardBottom - 2
    $rightCardComboScrollOffset = Get-VerticalScrollbarOffsetAfterDrag $rightCardViewportTop $rightCardViewportBottom $rightCardContentHeight $rightCardScrollStartY $rightCardScrollEndY
    $comboVisibleY = Get-ScrolledClientY $comboY $rightCardComboScrollOffset
    $comboPopupVisibleTop = Get-ScrolledClientY $comboPopupTop $rightCardComboScrollOffset
    $comboPopupHoverVisibleY = Get-ScrolledClientY $comboPopupHoverY $rightCardComboScrollOffset
    $comboPopupSelectVisibleY = Get-ScrolledClientY $comboPopupSelectY $rightCardComboScrollOffset
    $comboPopupScrollStartVisibleY = Get-ScrolledClientY $comboPopupScrollStartY $rightCardComboScrollOffset
    $comboPopupScrollEndVisibleY = Get-ScrolledClientY $comboPopupScrollEndY $rightCardComboScrollOffset
    $chipStripVisibleY = Get-ScrolledClientY $chipStripY $rightCardComboScrollOffset
    $knobStartVisibleY = Get-ScrolledClientY $knobStartY $rightCardComboScrollOffset
    $knobEndVisibleY = Get-ScrolledClientY $knobEndY $rightCardComboScrollOffset
    $noteVisibleY = Get-ScrolledClientY $noteY $rightCardComboScrollOffset
    $comboPopupDiffLeft = $clientBounds.Left + $controlLeft + (Scale-Logical 12)
    $comboPopupDiffTop = $clientBounds.Top + $comboPopupVisibleTop + (Scale-Logical 12)
    $comboPopupDiffRight = $clientBounds.Left + $controlLeft + $controlWidth - (Scale-Logical 24)
    $comboPopupDiffBottom = $clientBounds.Top + $comboPopupVisibleTop + (Scale-Logical 108)
    $previewViewportLeft = $leftControlLeft + (Scale-Logical 12)
    $previewViewportTop = $previewTop + (Scale-Logical 12)
    $previewViewportRight = $leftControlLeft + $leftControlWidth - (Scale-Logical 30)
    $previewViewportBottom = $previewTop + $previewHeight - (Scale-Logical 30)
    $previewHScrollStartX = $previewViewportLeft + (Scale-Logical 24)
    $previewHScrollEndX = $previewViewportRight - (Scale-Logical 28)
    $previewHScrollY = $previewTop + $previewHeight - (Scale-Logical 18)
    $previewVScrollX = $leftControlLeft + $leftControlWidth - (Scale-Logical 18)
    $previewVScrollStartY = $previewViewportTop + (Scale-Logical 16)
    $previewVScrollEndY = $previewViewportBottom - (Scale-Logical 22)
    $resetButtonX = $leftControlLeft + [int][Math]::Round($leftControlWidth * 0.5)
    $resetButtonY = $resetButtonTop + [int][Math]::Round($controlHeight * 0.5)
    $checkboxX = $leftControlLeft + [int][Math]::Round($leftControlWidth * 0.58)
    $checkboxY = $checkboxTop + [int][Math]::Round($controlHeight * 0.5)
    $radio1X = $leftControlLeft + [int][Math]::Round($leftControlWidth * 0.58)
    $radio1Y = $radio1Top + [int][Math]::Round($controlHeight * 0.5)
    $radio2X = $leftControlLeft + [int][Math]::Round($leftControlWidth * 0.58)
    $radio2Y = $radio2Top + [int][Math]::Round($controlHeight * 0.5)
    $sliderStartX = $leftControlLeft + (Scale-Logical 24)
    $sliderEndX = $leftControlLeft + $leftControlWidth - (Scale-Logical 24)
    $sliderY = $sliderTop + (Scale-Logical 26)
    $knobX = $controlLeft + [int][Math]::Round($controlWidth * 0.5)
    $knobStartY = $knobTop + (Scale-Logical 42)
    $knobEndY = $knobTop + (Scale-Logical 78)
    $menuLabels = @('文件(F)', '编辑(E)', '视图(V)', '帮助(H)')
    $menuItemWidths = @()
    foreach ($menuLabel in $menuLabels) {
        $menuItemWidths += (Measure-MenuWidth $menuLabel)
    }
    $menuClientStartX = Scale-Logical 208
    $menuClientY = [int][Math]::Round($captionHeight * 0.5)
    $menuCenters = @()
    $menuCursorX = $menuClientStartX
    foreach ($menuWidth in $menuItemWidths) {
        $menuCenters += [int][Math]::Round($menuCursorX + ($menuWidth * 0.5))
        $menuCursorX += $menuWidth
    }
    $fileMenuScreenPoint = Get-ScreenPoint $menuCenters[0] $menuClientY
    $editMenuScreenPoint = Get-ScreenPoint $menuCenters[1] $menuClientY
}

# @brief 测量悬停与静止截图差值，必要时重拍一次
function Measure-FadeDelta {
    param([string]$HoverShot, [string]$IdleShot, [double]$Left, [double]$Top, [double]$Right, [double]$Bottom)
    $delta = Measure-ImageRectDifference (Join-Path $PicDir $HoverShot) (Join-Path $PicDir $IdleShot) $Left $Top $Right $Bottom 3
    if ($delta -ge 1.0) { return $delta }
    Move-MouseScreen (Get-ScreenPoint $cardHoverExitX $cardHoverExitY).X (Get-ScreenPoint $cardHoverExitX $cardHoverExitY).Y $script:Delays.HoverMoveMs
    Start-Sleep -Milliseconds (Get-DelayMs 'FadeRetryMs')
    Save-Capture $IdleShot
    [AsyncSaver]::WaitAll()
    $retry = Measure-ImageRectDifference (Join-Path $PicDir $HoverShot) (Join-Path $PicDir $IdleShot) $Left $Top $Right $Bottom 3
    if ($retry -gt $delta) { return $retry }
    return $delta
}

# @brief 只读检查 R18 旧硬切换函数是否被显式解锁（默认应为 $false）
function Test-LegacyImeSwitchAvailable {
    $ensure = Get-Command -Name 'Ensure-Ime' -ErrorAction SilentlyContinue
    $pinyin = Get-Command -Name 'Enable-PinyinIme' -ErrorAction SilentlyContinue
    return [bool]($ensure -and $pinyin)
}

# 硬切换脚本（legacy/ImeHardSwitch.ps1）已删除，本文件不再提供该回退路径。