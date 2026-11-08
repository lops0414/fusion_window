param([string]$Exe='D:\contribute\fusion_window\build\Release\fusion_window.exe',[string]$Out='D:\contribute\fusion_window\artifacts\m1_visual\5f2',[string]$Name='fusion_window')
$ErrorActionPreference='Stop'; Add-Type -AssemblyName System.Drawing
Add-Type -Namespace SW -Name V -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint f,int dx,int dy,uint d,UIntPtr e);
[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h,uint m,IntPtr w,IntPtr l);
'@
[SW.V]::SetProcessDpiAwarenessContext([IntPtr](-4))|Out-Null
function Shot([IntPtr]$h,[string]$n){ $r=New-Object SW.V+RECT; [SW.V]::GetWindowRect($h,[ref]$r)|Out-Null; $b=New-Object System.Drawing.Bitmap ($r.right-$r.left),($r.bottom-$r.top); $g=[System.Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($r.left,$r.top,0,0,$b.Size); $b.Save((Join-Path $Out $n),[System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $b.Dispose() }
function At([IntPtr]$h,[int]$x,[int]$y){ $p=New-Object SW.V+POINT; $p.x=$x; $p.y=$y; [SW.V]::ClientToScreen($h,[ref]$p)|Out-Null; [SW.V]::SetCursorPos($p.x,$p.y)|Out-Null }
function KeyReal([int]$vk){ [SW.V]::keybd_event([byte]$vk,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60; [SW.V]::keybd_event([byte]$vk,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 220 }
Get-Process $Name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400
$p=Start-Process -FilePath $Exe -PassThru; $h=[IntPtr]::Zero
for($i=0;$i -lt 150;$i++){ Start-Sleep -Milliseconds 200; $p.Refresh(); if($p.HasExited){throw 'exited'}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
Start-Sleep -Milliseconds 4500
for($i=0;$i -lt 10;$i++){ [SW.V]::SetForegroundWindow($h)|Out-Null; Start-Sleep -Milliseconds 150; if([SW.V]::GetForegroundWindow() -eq $h){break} }
if([SW.V]::GetForegroundWindow() -ne $h){ 'foreground failed'; }
At $h 486 30; Start-Sleep -Milliseconds 200
[SW.V]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60; [SW.V]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 500
Shot $h 'r43k_open.png'
KeyReal 0x27; Shot $h 'r43k_right.png'
KeyReal 0x28; Shot $h 'r43k_down.png'
KeyReal 0x25; Shot $h 'r43k_left.png'
KeyReal 0x1B; Shot $h 'r43k_esc.png'
[SW.V]::SetCursorPos(4,4)|Out-Null
[SW.V]::PostMessageW($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null; Start-Sleep -Milliseconds 800
if(-not $p.HasExited){$p.Kill()}; 'r43k done'