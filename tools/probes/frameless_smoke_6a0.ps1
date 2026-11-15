Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public class FS {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h,IntPtr hdc,uint f);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
}
"@
[void][FS]::SetProcessDpiAwarenessContext([IntPtr](-4))
$p = Start-Process -FilePath 'D:\contribute\fusion_window\build\Release\ui_frameless.exe' -PassThru
$h=[IntPtr]::Zero
for($i=0;$i -lt 150;$i++){ Start-Sleep -Milliseconds 100; $p.Refresh(); if($p.HasExited){throw "exited"}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
for($i=0;$i -lt 25;$i++){ [void][FS]::SetForegroundWindow($h); Start-Sleep -Milliseconds 120; if([FS]::GetForegroundWindow() -eq $h){break} }
Start-Sleep -Milliseconds 900
$r=New-Object FS+RECT; [void][FS]::GetWindowRect($h,[ref]$r)
$b=New-Object System.Drawing.Bitmap ($r.Right-$r.Left),($r.Bottom-$r.Top)
$g=[System.Drawing.Graphics]::FromImage($b); $hd=$g.GetHdc(); [void][FS]::PrintWindow($h,$hd,2); $g.ReleaseHdc($hd)
$b.Save('D:\contribute\fusion_window\artifacts\m1_visual\6a0\frameless_smoke.png',[System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $b.Dispose()
[void][FS]::PostMessage($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)
Start-Sleep -Milliseconds 900
$p.Refresh()
Write-Output ("frameless closed=" + $p.HasExited)
if(!$p.HasExited){$p.Kill()}
