param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m1_visual\5f2',
    [string]$ProcessName = 'fusion_window'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace SW -Name I -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, uint data, UIntPtr extra);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
'@
[SW.I]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
function Shot([IntPtr]$h, [string]$Name) {
    $wr = New-Object SW.I+RECT
    [SW.I]::GetWindowRect($h, [ref]$wr) | Out-Null
    $w = $wr.right - $wr.left; $ht = $wr.bottom - $wr.top
    $bmp = New-Object System.Drawing.Bitmap $w, $ht
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($wr.left, $wr.top, 0, 0, $bmp.Size)
    $bmp.Save((Join-Path $OutDir $Name), [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
}
Get-Process $ProcessName -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
if ($h -eq [IntPtr]::Zero) { throw 'no window' }
Start-Sleep -Milliseconds 4500
[SW.I]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
[SW.I]::SetCursorPos(4, 4) | Out-Null
Start-Sleep -Milliseconds 600
Shot $h 'real_default.png'
$pt = New-Object SW.I+POINT; $pt.x = 486; $pt.y = 30
[SW.I]::ClientToScreen($h, [ref]$pt) | Out-Null
[SW.I]::SetCursorPos($pt.x, $pt.y) | Out-Null
Start-Sleep -Milliseconds 900
Shot $h 'real_hover.png'
[SW.I]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 150
[SW.I]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 700
Shot $h 'real_click.png'
[SW.I]::PostMessageW($h, 0x0100, [IntPtr]0x1B, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 500
Shot $h 'real_esc.png'
[SW.I]::SetCursorPos(4, 4) | Out-Null
[SW.I]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 800
if (-not $p.HasExited) { $p.Kill() }