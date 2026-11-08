Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class ShellProbe2 {
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
  public struct SHELLEXECUTEINFO {
    public int cbSize; public uint fMask; public IntPtr hwnd;
    [MarshalAs(UnmanagedType.LPWStr)] public string lpVerb;
    [MarshalAs(UnmanagedType.LPWStr)] public string lpFile;
    [MarshalAs(UnmanagedType.LPWStr)] public string lpParameters;
    [MarshalAs(UnmanagedType.LPWStr)] public string lpDirectory;
    public int nShow; public IntPtr hInstApp; public IntPtr lpIDList;
    [MarshalAs(UnmanagedType.LPWStr)] public string lpClass;
    public IntPtr hkeyClass; public uint dwHotKey; public IntPtr hIcon; public IntPtr hProcess;
  }
  [DllImport("shell32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern bool ShellExecuteEx(ref SHELLEXECUTEINFO info);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint procId);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  public delegate bool EnumProc(IntPtr h, IntPtr p);
}
"@

function Invoke-ShellProbe([string]$path, [string]$label) {
  $sei = New-Object ShellProbe2+SHELLEXECUTEINFO
  $sei.cbSize = [System.Runtime.InteropServices.Marshal]::SizeOf($sei)
  $sei.fMask = 0x00000040
  $sei.lpVerb = 'open'
  $sei.lpFile = $path
  $sei.nShow = 1
  $ok = [ShellProbe2]::ShellExecuteEx([ref]$sei)
  $err = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
  Start-Sleep -Milliseconds 1200
  $hits = New-Object System.Collections.ArrayList
  $cb = [ShellProbe2+EnumProc]{ param($h,$p)
    if ([ShellProbe2]::IsWindowVisible($h)) {
      $sb = New-Object System.Text.StringBuilder 512
      [void][ShellProbe2]::GetWindowText($h, $sb, 512)
      $t = $sb.ToString()
      if ($t.Length -gt 0) {
        $procId = 0
        [void][ShellProbe2]::GetWindowThreadProcessId($h, [ref]$procId)
        $pname = (Get-Process -Id $procId -ErrorAction SilentlyContinue).ProcessName
        [void]$hits.Add(('{0}|{1}|{2}|{3}' -f $procId, $pname, $t, $h))
      }
    }
    return $true
  }
  [void][ShellProbe2]::EnumWindows($cb, [IntPtr]::Zero)
  Write-Output ("[" + $label + "] ok=" + $ok + " err=" + $err)
  $hits | Where-Object { $_ -match '保护|SmartScreen|安全警告|无法识别|风险' } | ForEach-Object { "  BLOCK: $_" }
  # 关闭拦截弹窗，避免挡住用户
  $hits | Where-Object { $_ -match '保护|SmartScreen|安全警告' } | ForEach-Object {
    $h = [IntPtr][long](($_ -split '\|')[3])
    [void][ShellProbe2]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
  }
  Start-Sleep -Milliseconds 300
}

Invoke-ShellProbe 'C:\Windows\System32\notepad.exe' 'control-notepad'
Invoke-ShellProbe 'D:\contribute\fusion_window\build\Release\ui_hello.exe' 'our-exe'
Get-Process notepad,ui_hello -ErrorAction SilentlyContinue | Stop-Process -Force
'probe2 done'