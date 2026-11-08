Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class SP3 {
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
  public struct SEI {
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
  public static extern bool ShellExecuteEx(ref SEI info);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint procId);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  public delegate bool EnumProc(IntPtr h, IntPtr p);
}
"@

$targets = @(
  @{ Label = 'notepad'; Path = 'C:\Windows\System32\notepad.exe' },
  @{ Label = 'our-ui_hello'; Path = 'D:\contribute\fusion_window\build\Release\ui_hello.exe' }
)

foreach ($t in $targets) {
  $sei = New-Object SP3+SEI
  $sei.cbSize = [System.Runtime.InteropServices.Marshal]::SizeOf($sei)
  $sei.fMask = 0x00000040
  $sei.lpVerb = 'open'
  $sei.lpFile = $t.Path
  $sei.nShow = 1
  $ok = [SP3]::ShellExecuteEx([ref]$sei)
  $err = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
  Write-Output ('[' + $t.Label + '] ok=' + $ok + ' err=' + $err + ' hProcess=' + $sei.hProcess)
  Start-Sleep -Milliseconds 1500
  $hits = New-Object System.Collections.ArrayList
  [void][SP3]::EnumWindows({
    param($h, $p)
    if ([SP3]::IsWindowVisible($h)) {
      $sb = New-Object System.Text.StringBuilder 512
      [void][SP3]::GetWindowText($h, $sb, 512)
      $txt = $sb.ToString()
      if ($txt.Length -gt 0) {
        $procId = 0
        [void][SP3]::GetWindowThreadProcessId($h, [ref]$procId)
        $name = ''
        $proc = Get-Process -Id $procId -ErrorAction SilentlyContinue
        if ($proc) { $name = $proc.ProcessName }
        [void]$hits.Add(($name + ' | ' + $txt + ' | ' + $h))
      }
    }
    return $true
  }, [IntPtr]::Zero)
  $hits | Where-Object { $_ -match '保护|安全警告|无法识别|SmartScreen' } | ForEach-Object { '  BLOCK: ' + $_ }
  foreach ($hit in $hits) {
    if ($hit -match '保护|安全警告|无法识别') {
      $hwnd = [IntPtr][long](($hit -split '\|')[2].Trim())
      [void][SP3]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    }
  }
  Start-Sleep -Milliseconds 400
}

Get-Process notepad,ui_hello -ErrorAction SilentlyContinue | Stop-Process -Force
'probe3 done'