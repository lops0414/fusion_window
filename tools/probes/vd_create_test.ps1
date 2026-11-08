$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
. "$root\artifacts\selftest\shared\VirtualDesktop.ps1"

'@
}

function WindowIdOf($exe) {
    $p = Start-Process -FilePath $exe -PassThru
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 150; $i++) {
        Start-Sleep -Milliseconds 200; $p.Refresh()
        if ($p.HasExited) { throw 'exited' }
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
    }
    Start-Sleep -Milliseconds 800
    $id = [FusionVD]::WindowDesktopId($h)
    return @{ Proc = $p; Hwnd = $h; Id = $id }
}

$exe = "$root\build\Release\ui_gallery.exe"
$a = WindowIdOf $exe
Write-Host ("before: desktop={0}" -f $a.Id)

New-VirtualDesktop      # Win+Ctrl+D via SendInput
Start-Sleep -Milliseconds 500

$b = WindowIdOf $exe
Write-Host ("after : desktop={0}  createdNewDesktop={1}" -f $b.Id, ($b.Id -ne $a.Id))

# 关掉两个实例
foreach ($x in @($a, $b)) {
    [FusionVD] -as [type] | Out-Null
}
Add-Type -Namespace VDK2 -Name M -MemberDefinition '[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);'
foreach ($x in @($a, $b)) {
    [VDK2.M]::PostMessageW($x.Hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
}
Start-Sleep -Milliseconds 1500
foreach ($x in @($a, $b)) { $x.Proc.Refresh(); if (-not $x.Proc.HasExited) { $x.Proc.Kill() } }
Write-Host 'done'