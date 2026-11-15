param([string]$Out)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public class DM {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32.dll")] public static extern void mouse_event(uint f,int dx,int dy,uint d,IntPtr e);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h,IntPtr hdc,uint f);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
 [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a,uint b,bool t);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X,Y; }
}
"@
[void][DM]::SetProcessDpiAwarenessContext([IntPtr](-4))
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath 'D:\contribute\fusion_window\build\Release\fusion_window.exe' -PassThru
for($i=0;$i -lt 200;$i++){ Start-Sleep -Milliseconds 100; $p.Refresh(); if($p.HasExited){throw 'exited'}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
$ok=$false
for($i=0;$i -lt 40;$i++){
  [void][DM]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150
  if([DM]::GetForegroundWindow() -eq $h){$ok=$true;break}
  $f=[DM]::GetForegroundWindow()
  if($f -ne [IntPtr]::Zero){ [uint32]$pid=0; $t=[DM]::GetWindowThreadProcessId($f,[ref]$pid); $self=[DM]::GetCurrentThreadId()
    if($t -ne 0 -and $t -ne $self){ [void][DM]::AttachThreadInput($self,$t,$true); [void][DM]::SetForegroundWindow($h); [void][DM]::AttachThreadInput($self,$t,$false); Start-Sleep -Milliseconds 180; if([DM]::GetForegroundWindow() -eq $h){$ok=$true;break} } }
}
if(-not $ok){$p.Kill();throw 'demo foreground gate failed'}
$r=New-Object DM+RECT; [void][DM]::GetWindowRect($h,[ref]$r)
$cl=New-Object DM+RECT; [void][DM]::GetClientRect($h,[ref]$cl)
$o=New-Object DM+POINT; [void][DM]::ClientToScreen($h,[ref]$o)
$scale=($cl.Right-$cl.Left)/960.0
[void][DM]::SetCursorPos($o.X+[int](240*$scale), $o.Y+[int](14*$scale))
Start-Sleep -Milliseconds 200
[DM]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 70
[DM]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
Start-Sleep -Milliseconds 900
$bmp=New-Object System.Drawing.Bitmap ($cl.Right-$cl.Left),($cl.Bottom-$cl.Top)
$g=[System.Drawing.Graphics]::FromImage($bmp)
$hdc=$g.GetHdc(); [void][DM]::PrintWindow($h,$hdc,2); $g.ReleaseHdc($hdc); $g.Dispose()
$bmp.Save($Out,[System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
[void][DM]::PostMessage($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)
Start-Sleep -Milliseconds 700
$p.Refresh(); if(-not $p.HasExited){$p.Kill()}
Write-Output 'demo shot ok'
