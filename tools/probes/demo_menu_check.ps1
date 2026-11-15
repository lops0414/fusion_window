Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public class D1 {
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
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X,Y; }
}
"@
[void][D1]::SetProcessDpiAwarenessContext([IntPtr](-4))
$p = Start-Process -FilePath 'D:\contribute\fusion_window\build\Release\fusion_window.exe' -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
for($i=0;$i -lt 20;$i++){ [void][D1]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if([D1]::GetForegroundWindow() -eq $h){break} }
$r=New-Object D1+RECT; [void][D1]::GetWindowRect($h,[ref]$r)
$cr=New-Object D1+RECT; [void][D1]::GetClientRect($h,[ref]$cr)
$o=New-Object D1+POINT; [void][D1]::ClientToScreen($h,[ref]$o)
$s = ($cr.Right-$cr.Left)/960.0
Write-Output ("client=" + ($cr.Right-$cr.Left) + "x" + ($cr.Bottom-$cr.Top) + " scale=" + $s)
[void][D1]::SetCursorPos($o.X + [int](240*$s), $o.Y + [int](14*$s))
Start-Sleep -Milliseconds 200
[D1]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 70
[D1]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
Start-Sleep -Milliseconds 800
$b=New-Object System.Drawing.Bitmap ($r.Right-$r.Left),($r.Bottom-$r.Top)
$g=[System.Drawing.Graphics]::FromImage($b); $hd=$g.GetHdc(); [void][D1]::PrintWindow($h,$hd,2); $g.ReleaseHdc($hd)
$b.Save('D:\contribute\fusion_window\artifacts\m1_visual\5f2\demo_menu_after_6c.png',[System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $b.Dispose()
[void][D1]::PostMessage($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)
Start-Sleep -Milliseconds 700
if(!$p.HasExited){$p.Kill()}
Write-Output "done"
