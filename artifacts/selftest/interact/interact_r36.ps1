param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m1_visual\5f2',
    [string]$ProcessName = 'fusion_window'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace SW -Name R -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
[StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)] public struct WNDTEXT { [MarshalAs(UnmanagedType.ByValTStr, SizeConst=256)] public string text; }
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
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, System.Text.StringBuilder s, int n);
'@
[SW.R]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
function MakeLP([int]$x,[int]$y){ [IntPtr](($x -band 0xFFFF) -bor (($y -band 0xFFFF) -shl 16)) }
function Shot([IntPtr]$h,[string]$Name){
    $wr=New-Object SW.R+RECT; [SW.R]::GetWindowRect($h,[ref]$wr)|Out-Null
    $bmp=New-Object System.Drawing.Bitmap ($wr.right-$wr.left),($wr.bottom-$wr.top)
    $g=[System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($wr.left,$wr.top,0,0,$bmp.Size)
    $bmp.Save((Join-Path $OutDir $Name),[System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
}
function C2S([IntPtr]$h,[int]$x,[int]$y){
    $p=New-Object SW.R+POINT; $p.x=$x; $p.y=$y; [SW.R]::ClientToScreen($h,[ref]$p)|Out-Null; return $p
}
function MoveReal([IntPtr]$h,[int]$x,[int]$y){ $p=C2S $h $x $y; [SW.R]::SetCursorPos($p.x,$p.y)|Out-Null }
function ClickReal([IntPtr]$h,[int]$x,[int]$y){
    MoveReal $h $x $y; Start-Sleep -Milliseconds 120
    [SW.R]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
    [SW.R]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400
}
function Key([IntPtr]$h,[int]$vk){ [SW.R]::PostMessageW($h,0x0100,[IntPtr]$vk,[IntPtr]0x00010001)|Out-Null; Start-Sleep -Milliseconds 350 }
function SysKey([IntPtr]$h,[int]$vk){ [SW.R]::PostMessageW($h,0x0104,[IntPtr]$vk,[IntPtr]0x00110001)|Out-Null; Start-Sleep -Milliseconds 350 }
function AltLetter([IntPtr]$h,[int]$vk){ SysKey $h 0x12; SysKey $h $vk; [SW.R]::PostMessageW($h,0x0105,[IntPtr]0x12,[IntPtr]0)|Out-Null; Start-Sleep -Milliseconds 250 }
function Title([IntPtr]$h){ $sb=New-Object System.Text.StringBuilder 256; [SW.R]::GetWindowTextW($h,$sb,256)|Out-Null; return $sb.ToString() }

Get-Process $ProcessName -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400
$p=Start-Process -FilePath $Exe -PassThru; $h=[IntPtr]::Zero
for($i=0;$i -lt 150;$i++){ Start-Sleep -Milliseconds 200; $p.Refresh(); if($p.HasExited){throw 'exited'}; if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
if($h -eq [IntPtr]::Zero){throw 'no window'}
Start-Sleep -Milliseconds 4500
[SW.R]::SetForegroundWindow($h)|Out-Null; Start-Sleep -Milliseconds 500
[SW.R]::SetCursorPos(4,4)|Out-Null; Start-Sleep -Milliseconds 600
Shot $h 'r36_rest.png'

# 1) hover animation: two frames ~80ms apart
$sw=[Diagnostics.Stopwatch]::StartNew()
MoveReal $h 486 30
Shot $h 'r36_anim_t0.png'
$t0=$sw.ElapsedMilliseconds
Start-Sleep -Milliseconds 80
Shot $h 'r36_anim_t80.png'
$t80=$sw.ElapsedMilliseconds
"R36 anim frames: t0=${t0}ms t80=${t80}ms"

# 2) real click opens File
ClickReal $h 486 30
Shot $h 'r36_click.png'
# 3) Esc closes
[SW.R]::PostMessageW($h,0x0100,[IntPtr]0x1B,[IntPtr]0)|Out-Null; Start-Sleep -Milliseconds 400
Shot $h 'r36_esc.png'

# 4) Help menu over diagnostics
ClickReal $h 906 30
Shot $h 'r36_help_over_diag.png'
# 5) trigger "About" row (popup top = 56 physical, first row center ~98)
ClickReal $h 906 98
Start-Sleep -Milliseconds 500
Shot $h 'r36_trigger_title.png'
"R36 trigger title: '$(Title $h)'"

# 6) keyboard: Alt+F, Right, Down, Enter, Esc
AltLetter $h 0x46
Shot $h 'r36_alt_f.png'
Key $h 0x27   # VK_RIGHT
Shot $h 'r36_key_right.png'
Key $h 0x28   # VK_DOWN
Shot $h 'r36_key_down.png'
Key $h 0x0D   # VK_RETURN
Shot $h 'r36_key_enter.png'
Key $h 0x1B
Shot $h 'r36_key_esc.png'

# 7) edge NCHITTEST
$wr=New-Object SW.R+RECT; [SW.R]::GetWindowRect($h,[ref]$wr)|Out-Null
function HitScreen([int]$x,[int]$y){ return [int][SW.R]::SendMessageW($h,0x0084,[IntPtr]::Zero,(MakeLP $x $y)) }
"R36 hittest: left=$(HitScreen ($wr.left+2) ([int](($wr.top+$wr.bottom)/2))) top=$(HitScreen ([int](($wr.left+$wr.right)/2)) ($wr.top+2)) right=$(HitScreen ($wr.right-2) ([int](($wr.top+$wr.bottom)/2))) bottom=$(HitScreen ([int](($wr.left+$wr.right)/2)) ($wr.bottom-2)) topleft=$(HitScreen ($wr.left+2) ($wr.top+2)) topright=$(HitScreen ($wr.right-2) ($wr.top+2))"

# 8) drag caption blank and restore
$before=New-Object SW.R+RECT; [SW.R]::GetWindowRect($h,[ref]$before)|Out-Null
MoveReal $h 1200 20; Start-Sleep -Milliseconds 200
[SW.R]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 200
for($i=1;$i -le 8;$i++){ $pp=C2S $h (1200+$i*10) (20+$i*5); [SW.R]::SetCursorPos($pp.x,$pp.y)|Out-Null; Start-Sleep -Milliseconds 40 }
Start-Sleep -Milliseconds 150; [SW.R]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400
$after=New-Object SW.R+RECT; [SW.R]::GetWindowRect($h,[ref]$after)|Out-Null
"R36 drag: moved=$((($after.left -ne $before.left) -or ($after.top -ne $before.top))) from=($($before.left),$($before.top)) to=($($after.left),$($after.top))"
[SW.R]::SetWindowPos($h,[IntPtr]::Zero,$before.left,$before.top,0,0,0x0001 -bor 0x0004 -bor 0x0010)|Out-Null
Start-Sleep -Milliseconds 400

# 9) double click caption -> IsZoomed toggle
$z0=[SW.R]::IsZoomed($h)
MoveReal $h 1200 20; Start-Sleep -Milliseconds 150
[SW.R]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); [SW.R]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 80
[SW.R]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); [SW.R]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 700
$z1=[SW.R]::IsZoomed($h)
"R36 double-click: before=$z0 after=$z1"
if($z1 -ne $z0){ [SW.R]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); [SW.R]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); [SW.R]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); [SW.R]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 600 }
[SW.R]::SetCursorPos(4,4)|Out-Null
[SW.R]::PostMessageW($h,0x0010,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null
Start-Sleep -Milliseconds 800
if(-not $p.HasExited){$p.Kill()}
"R36 closed: $($p.HasExited)"
