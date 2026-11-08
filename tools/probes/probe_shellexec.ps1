Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class ShellProbe {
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
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  public delegate bool EnumProc(IntPtr h, IntPtr p);
}
"@
$exe = 'D:\contribute\fusion_window\build\Release\ui_hello.exe'
$sei = New-Object ShellProbe+SHELLEXECUTEINFO
$sei.cbSize = [System.Runtime.InteropServices.Marshal]::SizeOf($sei)
$sei.fMask = 0x00000040   # SEE_MASK_NOCLOSEPROCESS
$sei.lpVerb = 'open'
$sei.lpFile = $exe
$sei.nShow = 1
$ok = [ShellProbe]::ShellExecuteEx([ref]$sei)
'ShellExecuteEx ok=' + $ok + ' lastErr=' + [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
Start-Sleep -Milliseconds 1500
$hits = New-Object System.Collections.ArrayList
$cb = [ShellProbe+EnumProc]{ param($h,$p)
  if ([ShellProbe]::IsWindowVisible($h)) {
    $sb = New-Object System.Text.StringBuilder 512
    [void][ShellProbe]::GetWindowText($h, $sb, 512)
    $t = $sb.ToString()
    if ($t.Length -gt 0) {
      $pid = 0
      [void][ShellProbe]::GetWindowThreadProcessId($h, [ref]$pid)
      [void]$hits.Add(('{0}|{1}|{2}' -f $pid, $t, $h))
    }
  }
  return $true
}
[void][ShellProbe]::EnumWindows($cb, [IntPtr]::Zero)
$hits | Where-Object { $_ -match '保护|SmartScreen|安全警告|无法识别' } | ForEach-Object { 'BLOCKING: ' + $_ }
$hits | Where-Object { $_ -match 'ui_hello|Hello' } | ForEach-Object { 'APP: ' + $_ }
# 关掉可能出现的拦截弹窗与测试进程
$hits | Where-Object { $_ -match '保护|SmartScreen|安全警告' } | ForEach-Object {
  $h = [IntPtr][long]($_ -split '\|')[2]
  [void][ShellProbe]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
}
Start-Sleep -Milliseconds 300
Get-Process ui_hello -ErrorAction SilentlyContinue | Stop-Process -Force
'probe done'