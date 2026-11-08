param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m1_visual\5f2',
    [string]$ProcessName = 'fusion_window'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace SW -Name D -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, UIntPtr e);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
[DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
[DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
'@
[SW.D]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
function Shot([IntPtr]$h,[string]$Name){
    $wr=New-Object SW.D+RECT; [SW.D]::GetWindowRect($h,[ref]$wr)|Out-Null
    $bmp=New-Object System.Drawing.Bitmap ($wr.right-$wr.left),($wr.bottom-$wr.top)
    $g=[System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($wr.left,$wr.top,0,0,$bmp.Size)
    $bmp.Save((Join-Path $OutDir $Name),[System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
}
function C2S([IntPtr]$h,[int]$x,[int]$y){ $p=New-Object SW.D+POINT; $p.x=$x; $p.y=$y; [SW.D]::ClientToScreen($h,[ref]$p)|Out-Null; return $p }
function HoverTo([IntPtr]$h,[int]$x,[int]$y){ $p=C2S $h $x $y; [SW.D]::SetCursorPos($p.x,$p.y)|Out-Null }
function Down(){ [SW.D]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero) }
function Up(){ [SW.D]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero) }
function Click([IntPtr]$h,[int]$x,[int]$y){ HoverTo $h $x $y; Start-Sleep -Milliseconds 150; Down; Start-Sleep -Milliseconds 80; Up; Start-Sleep -Milliseconds 500 }
function Rect([IntPtr]$h){ $r=New-Object SW.D+RECT; [SW.D]::GetWindowRect($h,[ref]$r)|Out-Null; return $r }

Get-Process $ProcessName -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400
$p=Start-Process -FilePath $Exe -PassThru; $h=[IntPtr]::Zero
for($i=0;$i -lt 150;$i++){ Start-Sleep -Milliseconds 200; $p.Refresh(); if($p.HasExited){throw 'exited'}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
if($h -eq [IntPtr]::Zero){throw 'no window'}
Start-Sleep -Milliseconds 4500
[SW.D]::SetForegroundWindow($h)|Out-Null; Start-Sleep -Milliseconds 500
[SW.D]::SetCursorPos(4,4)|Out-Null; Start-Sleep -Milliseconds 600
Shot $h 'r37_rest.png'

# 1) hover via NCMOUSEMOVE -> HTCAPTION band
HoverTo $h 486 30; Start-Sleep -Milliseconds 700
Shot $h 'r37_hover.png'

# 2) click without moving -> open File (EXITSIZEMOVE path)
Click $h 486 30
Shot $h 'r37_click.png'
[SW.D]::PostMessageW($h,0x0100,[IntPtr]0x1B,[IntPtr]0)|Out-Null; Start-Sleep -Milliseconds 900

# 3) press on menu item and drag 60px -> window moves, menu must NOT open
$b=Rect $h
HoverTo $h 486 30; Start-Sleep -Milliseconds 150; Down; Start-Sleep -Milliseconds 150
for($i=1;$i -le 6;$i++){ $q=C2S $h (486+$i*10) (30+$i*10); [SW.D]::SetCursorPos($q.x,$q.y)|Out-Null; Start-Sleep -Milliseconds 50 }
Start-Sleep -Milliseconds 150; Up; Start-Sleep -Milliseconds 500
$a=Rect $h
Shot $h 'r37_drag_item.png'
"R37 drag-on-item: moved=$((($a.left -ne $b.left) -or ($a.top -ne $b.top))) from=($($b.left),$($b.top)) to=($($a.left),$($a.top))"
# park and check no popup remains
HoverTo $h 4 4; Start-Sleep -Milliseconds 500
Shot $h 'r37_after_drag.png'
# restore window position
[SW.D]::SetWindowPos($h,[IntPtr]::Zero,$b.left,$b.top,0,0,0x0001 -bor 0x0004 -bor 0x0010)|Out-Null
Start-Sleep -Milliseconds 400

# 4) drag on title text
$b=Rect $h
HoverTo $h 600 30; Start-Sleep -Milliseconds 150; Down; Start-Sleep -Milliseconds 150
for($i=1;$i -le 6;$i++){ $q=C2S $h (600+$i*10) (30+$i*8); [SW.D]::SetCursorPos($q.x,$q.y)|Out-Null; Start-Sleep -Milliseconds 50 }
Start-Sleep -Milliseconds 150; Up; Start-Sleep -Milliseconds 400
$a=Rect $h
"R37 drag-on-title: moved=$((($a.left -ne $b.left) -or ($a.top -ne $b.top))) from=($($b.left),$($b.top)) to=($($a.left),$($a.top))"
[SW.D]::SetWindowPos($h,[IntPtr]::Zero,$b.left,$b.top,0,0,0x0001 -bor 0x0004 -bor 0x0010)|Out-Null
Start-Sleep -Milliseconds 400

# 5) double-click maximize/restore
$z0=[SW.D]::IsZoomed($h)
HoverTo $h 1200 20; Start-Sleep -Milliseconds 150
Down; Up; Start-Sleep -Milliseconds 80; Down; Up; Start-Sleep -Milliseconds 700
$z1=[SW.D]::IsZoomed($h)
"R37 double-click: $z0 -> $z1"
if($z1 -ne $z0){ Down; Up; Start-Sleep -Milliseconds 80; Down; Up; Start-Sleep -Milliseconds 600 }
Shot $h 'r37_final.png'
[SW.D]::SetCursorPos(4,4)|Out-Null
[SW.D]::PostMessageW($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null; Start-Sleep -Milliseconds 800
if(-not $p.HasExited){$p.Kill()}
"R37 closed"

