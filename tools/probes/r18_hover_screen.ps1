Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public class R18 {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32.dll")] public static extern void mouse_event(uint f,int dx,int dy,uint d,IntPtr e);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left,top,right,bottom; }
}
"@
[void][R18]::SetProcessDpiAwarenessContext([IntPtr](-4))
$dir = 'D:\contribute\fusion_window\artifacts\r18'
New-Item -ItemType Directory -Force $dir | Out-Null
$p = Start-Process 'D:\contribute\fusion_window\build\Release\fusion_window.exe' -PassThru
Start-Sleep -Milliseconds 2800
$h = $p.MainWindowHandle
for ($i=0;$i -lt 10;$i++){ [void][R18]::SetForegroundWindow($h); Start-Sleep -Milliseconds 150; if([R18]::GetForegroundWindow() -eq $h){break} }
$r = New-Object R18+RECT; [void][R18]::GetWindowRect($h,[ref]$r)
$s = [R18]::GetDpiForWindow($h)/96.0
$w = $r.right-$r.left; $ht = $r.bottom-$r.top
function Grab([string]$n) {
  $b = New-Object System.Drawing.Bitmap $w, $ht
  $g = [System.Drawing.Graphics]::FromImage($b)
  $g.CopyFromScreen($r.left, $r.top, 0, 0, (New-Object System.Drawing.Size($w,$ht)))
  $b.Save((Join-Path $dir $n), [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $b.Dispose()
}
[void][R18]::SetCursorPos($r.left+[int]($w/2), $r.top+[int]($ht/2)); Start-Sleep -Milliseconds 700
Grab 'away.png'
[void][R18]::SetCursorPos($r.right-[int](26*$s), $r.top+[int](16*$s)); Start-Sleep -Milliseconds 800
Grab 'hover_close.png'
'grabbed'
[void][R18]::PostMessage($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero); Start-Sleep -Milliseconds 700
if(!$p.HasExited){$p.Kill()}