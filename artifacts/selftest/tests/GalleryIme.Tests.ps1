$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

Add-Type -ReferencedAssemblies "System.Drawing.dll" -TypeDefinition @"
using System;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Threading.Tasks;

public struct GPOINT { public int X; public int Y; }
public struct GRECT { public int Left; public int Top; public int Right; public int Bottom; }

public static class GNative {
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll", SetLastError = true)] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool GetClientRect(IntPtr hWnd, out GRECT rect);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool ClientToScreen(IntPtr hWnd, ref GPOINT point);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll", SetLastError = true)] public static extern void mouse_event(uint dwFlags, uint dx, uint dy, uint dwData, UIntPtr dwExtraInfo);
    [DllImport("user32.dll", SetLastError = true)] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdcBlt, uint nFlags);
}

public static class GSaver {
    public static void SaveAndWait(Bitmap bmp, string path) {
        try { bmp.Save(path, ImageFormat.Png); } catch { } finally { bmp.Dispose(); }
    }
}
"@

[void][GNative]::SetProcessDPIAware()

$root = Split-Path -Parent $ArtifactsDir
$exe = Join-Path $root "build\Debug\ui_gallery.exe"
$outDir = Join-Path $ArtifactsDir "pic\gallery_ime"
if (-not (Test-Path $outDir)) { New-Item -ItemType Directory -Force -Path $outDir | Out-Null }
$logDir = Join-Path $root "artifacts\log"
$logPath = Join-Path $logDir "tsf.log"

if (-not (Test-Path $exe)) { throw "找不到 $exe" }
foreach ($d in @($outDir, $logDir)) {
    if (-not (Test-Path $d)) { New-Item -ItemType Directory -Path $d -Force | Out-Null }
}
if (Test-Path $logPath) { Remove-Item $logPath -Force }

# 软切换路径（R18）：一律不激活真实输入法。
# 这里原来是 [Ime]::ActivatePinyin() 真拉微软拼音——正是 2026-11-01 把 ctfmon
# 打崩 93 次的那条路。现在只发合成输入，走的仍是同一段产品代码（TextInput 的
# TSF 写入路径），不需要系统输入法参与。-SkipIme 保留只为兼容旧命令行。
# 原 artifacts/ime_helper.cs 已并入本脚本（该文件已删除）。
# 仅供人工排查时对照硬切换路径；软 IME 自检不调用它。
if (-not ("Ime" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;

[ComImport, Guid("33c53a50-f456-4884-b049-85fd643ecfed"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface ITfInputProcessorProfiles
{
    int Register(ref Guid rclsid);
    int Unregister(ref Guid rclsid);
    int AddLanguageProfile(ref Guid rclsid, ushort langid, ref Guid guidProfile,
        [MarshalAs(UnmanagedType.LPWStr)] string desc, int cchDesc,
        [MarshalAs(UnmanagedType.LPWStr)] string iconFile, int cchFile, int iconIndex);
    int RemoveLanguageProfile(ref Guid rclsid, ushort langid, ref Guid guidProfile);
    int EnumInputProcessorInfo(out IntPtr ppenum);
    int GetDefaultLanguageProfile(ushort langid, ref Guid catid, out Guid clsid, out Guid profile);
    int SetDefaultLanguageProfile(ushort langid, ref Guid clsid, ref Guid profile);
    int ActivateLanguageProfile(ref Guid clsid, ushort langid, ref Guid profile);
}

public static class Ime
{
    static readonly Guid ClsProfiles = new Guid("33c53a50-f456-4884-b049-85fd643ecfed");
    static readonly Guid ClsPinyin = new Guid("81d4e9c9-1d3b-41bc-9e6c-4b40bf79e35e");
    static readonly Guid ProfPinyin = new Guid("fa550b04-5ad7-411f-a5ac-ca038ec515d7");

    static ITfInputProcessorProfiles Profiles()
    {
        Type t = Type.GetTypeFromCLSID(ClsProfiles);
        return (ITfInputProcessorProfiles)Activator.CreateInstance(t);
    }

    // 激活“微软拼音”这条 TSF profile。GetKeyboardLayout 只能切到
    // 中文(简体)-美式键盘，那个布局背后没有输入法。
    public static int ActivatePinyin()
    {
        Guid clsid = ClsPinyin;
        Guid prof = ProfPinyin;
        return Profiles().ActivateLanguageProfile(ref clsid, 0x0804, ref prof);
    }
}

public static class N
{
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, ref RECT r);
    [DllImport("user32.dll")] public static extern IntPtr GetTopWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, ref uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h, StringBuilder sb, int max);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("imm32.dll")] public static extern IntPtr ImmGetContext(IntPtr h);
    [DllImport("imm32.dll")] public static extern bool ImmReleaseContext(IntPtr h, IntPtr himc);
    [DllImport("imm32.dll")] public static extern bool ImmGetConversionStatus(IntPtr himc, ref int conv, ref int sent);

    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }

    public const uint WM_KEYDOWN = 0x0100;
    public const uint WM_KEYUP = 0x0101;
    public const uint WM_CHAR = 0x0102;
    public const uint WM_LBUTTONDOWN = 0x0201;
    public const uint WM_LBUTTONUP = 0x0202;
    public const int VK_CONTROL = 0x11;
    public const int VK_SHIFT = 0x10;
    public const int VK_SPACE = 0x20;
    public const int VK_A = 0x41;
    public const int VK_Z = 0x5A;
    public const int VK_DELETE = 0x2E;
    public const int VK_RETURN = 0x0D;

    public static int NativeMode(IntPtr hwnd)
    {
        IntPtr himc = ImmGetContext(hwnd);
        if (himc == IntPtr.Zero) { return -1; }
        int conv = 0, sent = 0;
        bool ok = ImmGetConversionStatus(himc, ref conv, ref sent);
        ImmReleaseContext(hwnd, himc);
        if (!ok) { return -1; }
        return conv;
    }
}
'@
}

$imeActive = $false
Write-Host 'ime-mode=soft（不激活真实输入法，仅合成输入）'

$env:FUSION_TSF_LOG = $logPath
$proc = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$proc.Refresh()
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq [IntPtr]::Zero) { throw "拿不到窗口句柄" }

[void][GNative]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 700

$origin = New-Object GPOINT
[void][GNative]::ClientToScreen($hwnd, [ref]$origin)
$rect = New-Object GRECT
[void][GNative]::GetClientRect($hwnd, [ref]$rect)

# 设计稿 1148 宽，用客户区实际宽度反推缩放比，不硬编码 DPI。
$scale = [math]::Round($rect.Right / 1148.0, 2)
$clickX = $origin.X + [int](165 * $scale)
$clickY = $origin.Y + [int](154 * $scale)
Write-Host ("client={0}x{1} scale={2} click=({3},{4})" -f $rect.Right, $rect.Bottom, $scale, $clickX, $clickY)

[void][GNative]::SetCursorPos($clickX, $clickY)
Start-Sleep -Milliseconds 300
[GNative]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
[GNative]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 900

if (-not $NoKeys) {
    foreach ($ch in $Keys.ToCharArray()) {
        $vk = [byte][char]::ToUpperInvariant($ch)
        [GNative]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 90
        [GNative]::keybd_event($vk, 0, 2, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 190
    }
    Start-Sleep -Milliseconds 1000

    # 再按一次空格选第一个候选：能上屏汉字说明组合真的成立并提交成功，
    # 只留下拼音字母则说明输入法根本没进入组合。
    [GNative]::keybd_event(0x20, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 130
    [GNative]::keybd_event(0x20, 0, 2, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 800
} else {
    # 不按键：只保留焦点，用来观察 placeholder 与 caret 是否对齐。
    Start-Sleep -Milliseconds 600
}

# 候选框是独立的系统窗口，PrintWindow 只截应用客户区，截不到它。
# FullScreen 走 CopyFromScreen 抓整个屏幕，候选框才可见。
if ($FullScreen) {
    $vs = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $bitmap = New-Object System.Drawing.Bitmap $vs.Width, $vs.Height
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $graphics.CopyFromScreen($vs.X, $vs.Y, 0, 0, $bitmap.Size, [System.Drawing.CopyPixelOperation]::SourceCopy)
    $graphics.Dispose()
} else {
    $bitmap = New-Object System.Drawing.Bitmap $rect.Right, $rect.Bottom
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $hdc = $graphics.GetHdc()
    [void][GNative]::PrintWindow($hwnd, $hdc, 2)
    $graphics.ReleaseHdc($hdc)
    $graphics.Dispose()
}
$shotPath = Join-Path $outDir $Shot
[GSaver]::SaveAndWait($bitmap, $shotPath)

Stop-Process -Id $proc.Id -Force
Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 350

Write-Host ("shot={0} exists={1}" -f $shotPath, (Test-Path $shotPath))
if (Test-Path $logPath) {
    Write-Host "--- tsf.log ---"
    Get-Content $logPath | Select-Object -First 40 | ForEach-Object { Write-Host $_ }
} else {
    Write-Host "tsf.log 未生成"
}