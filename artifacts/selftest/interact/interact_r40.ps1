param([string]$Exe='D:\contribute\fusion_window\build\Release\fusion_window.exe',[string]$Out='D:\contribute\fusion_window\artifacts\m1_visual\5f2',[string]$Name='fusion_window')
$ErrorActionPreference='Stop'; Add-Type -AssemblyName System.Drawing
Add-Type -Namespace SW -Name Z -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint f,int dx,int dy,uint d,UIntPtr e);
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h,uint m,IntPtr w,IntPtr l);
'@
[SW.Z]::SetProcessDpiAwarenessContext([IntPtr](-4))|Out-Null
function Shot([IntPtr]$h,[string]$n){ $r=New-Object SW.Z+RECT; [SW.Z]::GetWindowRect($h,[ref]$r)|Out-Null; $b=New-Object System.Drawing.Bitmap ($r.right-$r.left),($r.bottom-$r.top); $g=[System.Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($r.left,$r.top,0,0,$b.Size); $b.Save((Join-Path $Out $n),[System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $b.Dispose() }
function At([IntPtr]$h,[int]$x,[int]$y){ $p=New-Object SW.Z+POINT; $p.x=$x; $p.y=$y; [SW.Z]::ClientToScreen($h,[ref]$p)|Out-Null; [SW.Z]::SetCursorPos($p.x,$p.y)|Out-Null }
function Down(){ [SW.Z]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero) }
function Up(){ [SW.Z]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero) }
function Click([IntPtr]$h,[int]$x,[int]$y){ At $h $x $y; Start-Sleep -Milliseconds 150; Down; Start-Sleep -Milliseconds 60; Up; Start-Sleep -Milliseconds 500 }
function Rect([IntPtr]$h){ $r=New-Object SW.Z+RECT; [SW.Z]::GetWindowRect($h,[ref]$r)|Out-Null; return $r }
Get-Process $Name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400
$p=Start-Process -FilePath $Exe -PassThru; $h=[IntPtr]::Zero
for($i=0;$i -lt 150;$i++){ Start-Sleep -Milliseconds 200; $p.Refresh(); if($p.HasExited){throw 'exited'}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
Start-Sleep -Milliseconds 4500; [SW.Z]::SetForegroundWindow($h)|Out-Null; Start-Sleep -Milliseconds 500
[SW.Z]::SetCursorPos(4,4)|Out-Null; Start-Sleep -Milliseconds 500; Shot $h 'r40_rest.png'
# a) click File open, click File close
Click $h 486 30; Shot $h 'r40_a_open.png'
Click $h 486 30; Shot $h 'r40_a_closed.png'
# b) hold 300ms then release -> open
At $h 486 30; Start-Sleep -Milliseconds 150; Down; Start-Sleep -Milliseconds 300; Up; Start-Sleep -Milliseconds 500; Shot $h 'r40_b_hold.png'
[SW.Z]::PostMessageW($h,0x0100,[IntPtr]0x1B,[IntPtr]0)|Out-Null; Start-Sleep -Milliseconds 600
# c) press-drag on File -> window moves, menu closed
$b=Rect $h; At $h 486 30; Start-Sleep -Milliseconds 120; Down; Start-Sleep -Milliseconds 150
for($i=1;$i -le 6;$i++){ At $h (486+$i*10) (30+$i*10); Start-Sleep -Milliseconds 50 }
Up; Start-Sleep -Milliseconds 500; $a=Rect $h; Shot $h 'r40_c_drag.png'
"R40 c moved=$((($a.left -ne $b.left) -or ($a.top -ne $b.top)))"
[SW.Z]::SetWindowPos($h,[IntPtr]::Zero,$b.left,$b.top,0,0,0x0001 -bor 0x0004 -bor 0x0010)|Out-Null
Start-Sleep -Milliseconds 400
# R39: closed-state hover over four items, 300ms each
At $h 486 30; Start-Sleep -Milliseconds 300; Shot $h 'r39_h1.png'
At $h 626 30; Start-Sleep -Milliseconds 300; Shot $h 'r39_h2.png'
At $h 766 30; Start-Sleep -Milliseconds 300; Shot $h 'r39_h3.png'
At $h 906 30; Start-Sleep -Milliseconds 300; Shot $h 'r39_h4.png'
# d) click File open, then drag the open item 60px -> window moves, menu stays open
Click $h 486 30
$b=Rect $h; At $h 486 30; Start-Sleep -Milliseconds 150; Down; Start-Sleep -Milliseconds 150
for($i=1;$i -le 6;$i++){ At $h (486+$i*10) (30+$i*10); Start-Sleep -Milliseconds 50 }
Up; Start-Sleep -Milliseconds 500; $a=Rect $h
"R40 d moved=$((($a.left -ne $b.left) -or ($a.top -ne $b.top)))"
[SW.Z]::SetCursorPos(4,4)|Out-Null; Start-Sleep -Milliseconds 500; Shot $h 'r40_d.png'
[SW.Z]::SetWindowPos($h,[IntPtr]::Zero,$b.left,$b.top,0,0,0x0001 -bor 0x0004 -bor 0x0010)|Out-Null; Start-Sleep -Milliseconds 300
# e) blank click -> nothing; blank drag -> move only
Click $h 1200 20; [SW.Z]::SetCursorPos(4,4)|Out-Null; Start-Sleep -Milliseconds 400; Shot $h 'r40_e_click.png'
$b=Rect $h; At $h 1200 20; Start-Sleep -Milliseconds 120; Down; Start-Sleep -Milliseconds 150
for($i=1;$i -le 6;$i++){ At $h (1200+$i*10) (20+$i*10); Start-Sleep -Milliseconds 50 }
Up; Start-Sleep -Milliseconds 400; $a=Rect $h
"R40 e blank-drag moved=$((($a.left -ne $b.left) -or ($a.top -ne $b.top)))"
[SW.Z]::SetWindowPos($h,[IntPtr]::Zero,$b.left,$b.top,0,0,0x0001 -bor 0x0004 -bor 0x0010)|Out-Null
# R42⑤: open File, hover 打开近期, then leave -> flyout then popup close (t0 still visible, t+200 gone)
Click $h 486 30
At $h 486 98; Start-Sleep -Milliseconds 400; Shot $h 'r42_5_hover.png'
At $h 1300 600
Shot $h 'r42_5_t0.png'
Start-Sleep -Milliseconds 250
Shot $h 'r42_5_t200.png'
[SW.Z]::SetCursorPos(4,4)|Out-Null; Start-Sleep -Milliseconds 300
[SW.Z]::PostMessageW($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null; Start-Sleep -Milliseconds 800
if(-not $p.HasExited){$p.Kill()}; 'R40/R39 probe done'

