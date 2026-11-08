param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Offset
)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;

public static class SymResolve {
  [DllImport("dbghelp.dll", SetLastError = true, CharSet = CharSet.Unicode)]
  public static extern bool SymInitialize(IntPtr hProcess, string UserSearchPath, bool fInvadeProcess);
  [DllImport("dbghelp.dll", SetLastError = true, CharSet = CharSet.Unicode)]
  public static extern ulong SymLoadModuleEx(IntPtr hProcess, IntPtr hFile, string ImageName, string ModuleName, ulong BaseOfDll, uint DllSize, IntPtr Data, uint Flags);
  [DllImport("dbghelp.dll", SetLastError = true)]
  public static extern bool SymFromAddr(IntPtr hProcess, ulong Address, out ulong Displacement, IntPtr SymbolInfo);
  [DllImport("dbghelp.dll", SetLastError = true)]
  public static extern bool SymGetLineFromAddr64(IntPtr hProcess, ulong Address, out uint Displacement, IntPtr LineInfo);
  [DllImport("dbghelp.dll")]
  public static extern uint SymSetOptions(uint SymOptions);
  [DllImport("kernel32.dll")]
  public static extern IntPtr GetCurrentProcess();

  public static string Resolve(string exe, ulong baseAddr, ulong address) {
    SymSetOptions(0x00000002u | 0x00000004u | 0x00000010u);
    IntPtr proc = GetCurrentProcess();
    SymInitialize(proc, null, false);
    ulong loaded = SymLoadModuleEx(proc, IntPtr.Zero, exe, null, baseAddr, 0, IntPtr.Zero, 0);
    if (loaded == 0) { return "SymLoadModuleEx failed err=" + Marshal.GetLastWin32Error(); }
    IntPtr buf = Marshal.AllocHGlobal(84 + 1024);
    try {
      for (int i = 0; i < 84 + 1024; i++) { Marshal.WriteByte(buf, i, 0); }
      Marshal.WriteInt32(buf, 0, 88);
      Marshal.WriteInt32(buf, 80, 1024);
      ulong disp;
      bool ok = SymFromAddr(proc, address, out disp, buf);
      string sym = ok ? Marshal.PtrToStringAnsi(new IntPtr(buf.ToInt64() + 84)) : "(no symbol)";
      IntPtr lineBuf = Marshal.AllocHGlobal(40);
      string line = "";
      try {
        for (int i = 0; i < 40; i++) { Marshal.WriteByte(lineBuf, i, 0); }
        Marshal.WriteInt32(lineBuf, 0, 40);
        uint ldisp;
        if (SymGetLineFromAddr64(proc, address, out ldisp, lineBuf)) {
          uint lineNo = (uint)Marshal.ReadInt32(lineBuf, 16);
          IntPtr fname = Marshal.ReadIntPtr(lineBuf, 24);
          line = Marshal.PtrToStringAnsi(fname) + ":" + lineNo;
        }
      } finally { Marshal.FreeHGlobal(lineBuf); }
      return "sym=" + sym + " disp=0x" + disp.ToString("x") + (line != "" ? " at " + line : "");
    } finally { Marshal.FreeHGlobal(buf); }
  }
}
"@
$exePath = (Resolve-Path $Exe).Path
$base = 0x140000000
$addr = $base + [Convert]::ToUInt64($Offset, 16)
"exe=$exePath offset=$Offset addr=0x$($addr.ToString('x'))"
[SymResolve]::Resolve($exePath, [uint64]$base, [uint64]$addr)