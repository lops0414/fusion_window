Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public class GP {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h,IntPtr hdc,uint f);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X,Y; }
}
"@
[void][GP]::SetProcessDpiAwarenessContext([IntPtr](-4))
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p=Start-Process -FilePath 'D:\contribute\fusion_window\build\Release\ui_gallery.exe' -PassThru
for($i=0;$i -lt 200;$i++){ Start-Sleep -Milliseconds 100; $p.Refresh(); if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
for($i=0;$i -lt 30;$i++){ [void][GP]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if([GP]::GetForegroundWindow() -eq $h){break} }
Start-Sleep -Milliseconds 2000
$cl=New-Object GP+RECT; [void][GP]::GetClientRect($h,[ref]$cl)
$w=$cl.Right-$cl.Left; $ht=$cl.Bottom-$cl.Top
$bmp=New-Object System.Drawing.Bitmap $w,$ht
$g=[System.Drawing.Graphics]::FromImage($bmp); $hd=$g.GetHdc(); [void][GP]::PrintWindow($h,$hd,2); $g.ReleaseHdc($hd); $g.Dispose()
$bmp.Save('D:\contribute\fusion_window\artifacts\m1_visual\6a0b\pw_test.png',[System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
[void][GP]::PostMessage($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)
Start-Sleep -Milliseconds 700; $p.Refresh(); if(-not $p.HasExited){$p.Kill()}
Write-Output 'ok'
