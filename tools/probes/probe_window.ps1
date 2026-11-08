param([Parameter(Mandatory=$true)][string]$Exe,[string]$ProcessName='fusion_window')
$ErrorActionPreference = 'Stop'
Add-Type -Namespace P -Name W -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
[DllImport("user32.dll")] public static extern int GetSystemMetricsForDpi(int i, uint dpi);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
[DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT value, int size);
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
'@
[P.W]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
Get-Process $ProcessName -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 300
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i=0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 2500
$wr = New-Object P.W+RECT; [P.W]::GetWindowRect($h, [ref]$wr) | Out-Null
$cr = New-Object P.W+RECT; [P.W]::GetClientRect($h, [ref]$cr) | Out-Null
$pt = New-Object P.W+POINT; [P.W]::ClientToScreen($h, [ref]$pt) | Out-Null
$dpi = [P.W]::GetDpiForWindow($h)
$b = New-Object P.W+RECT; $hr = [P.W]::DwmGetWindowAttribute($h, 4, [ref]$b, 16)
$ef = New-Object P.W+RECT; $hr2 = [P.W]::DwmGetWindowAttribute($h, 9, [ref]$ef, 16)
"window rect=($($wr.left),$($wr.top))-$($wr.right),$($wr.bottom) size=$($wr.right-$wr.left)x$($wr.bottom-$wr.top)"
"client rect=0,0-$($cr.right),$($cr.bottom) size=$($cr.right)x$($cr.bottom) screenOrigin=($($pt.x),$($pt.y))"
"dpi=$dpi captionH(metric)=$([P.W]::GetSystemMetricsForDpi(4,$dpi)) frameY=$([P.W]::GetSystemMetricsForDpi(33,$dpi)) padded=$([P.W]::GetSystemMetricsForDpi(92,$dpi))"
"captionButtons hr=$hr rect=($($b.left),$($b.top))-$($b.right),$($b.bottom)"
"extendedFrame hr=$hr2 rect=($($ef.left),$($ef.top))-$($ef.right),$($ef.bottom)"
[P.W]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 800
$p.Refresh(); if (-not $p.HasExited) { $p.Kill(); 'close: killed' } else { 'close: ok' }