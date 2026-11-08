param([string]$Exe='D:\contribute\fusion_window\build\Release\fusion_window.exe',[string]$Out='D:\contribute\fusion_window\artifacts\m1_visual\5f2',[string]$Name='fusion_window')
$ErrorActionPreference='Stop'; Add-Type -AssemblyName System.Drawing
Add-Type -Namespace SW -Name Q -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint f,int dx,int dy,uint d,UIntPtr e);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h,uint m,IntPtr w,IntPtr l);
'@
[SW.Q]::SetProcessDpiAwarenessContext([IntPtr](-4))|Out-Null
function Shot([IntPtr]$h,[string]$n){ $r=New-Object SW.Q+RECT; [SW.Q]::GetWindowRect($h,[ref]$r)|Out-Null; $b=New-Object System.Drawing.Bitmap ($r.right-$r.left),($r.bottom-$r.top); $g=[System.Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($r.left,$r.top,0,0,$b.Size); $b.Save((Join-Path $Out $n),[System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $b.Dispose() }
function At([IntPtr]$h,[int]$x,[int]$y){ $p=New-Object SW.Q+POINT; $p.x=$x; $p.y=$y; [SW.Q]::ClientToScreen($h,[ref]$p)|Out-Null; [SW.Q]::SetCursorPos($p.x,$p.y)|Out-Null }
function Down(){ [SW.Q]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero) }
function Up(){ [SW.Q]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero) }
Get-Process $Name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400
$p=Start-Process -FilePath $Exe -PassThru; $h=[IntPtr]::Zero
for($i=0;$i -lt 150;$i++){ Start-Sleep -Milliseconds 200; $p.Refresh(); if($p.HasExited){throw 'exited'}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
Start-Sleep -Milliseconds 4500; [SW.Q]::SetForegroundWindow($h)|Out-Null; Start-Sleep -Milliseconds 500
[SW.Q]::SetCursorPos(4,4)|Out-Null; Start-Sleep -Milliseconds 600; Shot $h 'r42_rest.png'
At $h 486 30; Start-Sleep -Milliseconds 150; Down; Start-Sleep -Milliseconds 60; Up; Start-Sleep -Milliseconds 500
Shot $h 'r42_folded.png'
At $h 486 140; Start-Sleep -Milliseconds 450; Shot $h 'r42_hover_flyout.png'
Down; Start-Sleep -Milliseconds 60; Up; Start-Sleep -Milliseconds 400; Shot $h 'r43_click_parent.png'
At $h 800 140; Start-Sleep -Milliseconds 350; Shot $h 'r43_flyout_hover.png'
At $h 1300 600; Shot $h 'r42_t0.png'
Start-Sleep -Milliseconds 250; Shot $h 'r42_t200.png'
Start-Sleep -Milliseconds 300; Shot $h 'r42_t500.png'
[SW.Q]::SetCursorPos(4,4)|Out-Null; Start-Sleep -Milliseconds 300
[SW.Q]::PostMessageW($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null; Start-Sleep -Milliseconds 800
if(-not $p.HasExited){$p.Kill()}; 'r42 probe done'
