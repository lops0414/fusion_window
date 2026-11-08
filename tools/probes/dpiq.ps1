param([string]$Exe='D:\contribute\fusion_window\build\Release\ui_hello.exe')
$ErrorActionPreference='Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class DPIQ {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetDpiForSystem();
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern IntPtr GetThreadDpiAwarenessContext();
  [DllImport("user32.dll")] public static extern IntPtr SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
}
"@
Get-Process ui_hello -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(2000)|Out-Null }
$p=Start-Process -FilePath $Exe -PassThru
$h=[IntPtr]::Zero
for($i=0;$i -lt 100;$i++){ Start-Sleep -Milliseconds 100; $p.Refresh(); if($p.MainWindowHandle -ne [IntPtr]::Zero){$h=$p.MainWindowHandle;break} }
Start-Sleep -Milliseconds 800
$r=New-Object DPIQ+RECT; [DPIQ]::GetWindowRect($h,[ref]$r)|Out-Null
"before: rect=$($r.left),$($r.top),$($r.right),$($r.bottom) dpiWin=$([DPIQ]::GetDpiForWindow($h)) dpiSys=$([DPIQ]::GetDpiForSystem()) ctx=$([DPIQ]::GetThreadDpiAwarenessContext())"
$prev=[DPIQ]::SetThreadDpiAwarenessContext([IntPtr](-4))
"setthread prev=$prev err=$([Runtime.InteropServices.Marshal]::GetLastWin32Error()) ctxNow=$([DPIQ]::GetThreadDpiAwarenessContext())"
$r2=New-Object DPIQ+RECT; [DPIQ]::GetWindowRect($h,[ref]$r2)|Out-Null
"afterthread: rect=$($r2.left),$($r2.top),$($r2.right),$($r2.bottom)"
$prev2=[DPIQ]::SetProcessDpiAwarenessContext([IntPtr](-4))
"setprocess prev=$prev2 err=$([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
$r3=New-Object DPIQ+RECT; [DPIQ]::GetWindowRect($h,[ref]$r3)|Out-Null
"afterprocess: rect=$($r3.left),$($r3.top),$($r3.right),$($r3.bottom)"
[DPIQ]::PostMessageW($h,0x10,[IntPtr]::Zero,[IntPtr]::Zero)|Out-Null
Start-Sleep -Milliseconds 500
if(-not $p.HasExited){$p.Kill()}
