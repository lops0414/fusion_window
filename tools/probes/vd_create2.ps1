$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
. "$root\artifacts\selftest\shared\VirtualDesktop.ps1"
Add-Type -Namespace VD3 -Name M -MemberDefinition '[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);'

$exe = "$root\build\Release\ui_gallery.exe"
function Open-App {
    $p = Start-Process -FilePath $exe -PassThru
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 150; $i++) {
        Start-Sleep -Milliseconds 200; $p.Refresh()
        if ($p.HasExited) { throw 'exited' }
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
    }
    Start-Sleep -Milliseconds 900
    return [pscustomobject]@{ Proc = $p; Hwnd = $h; Id = [FusionVD]::WindowDesktopId($h) }
}
function Close-App($a) {
    [VD3.M]::PostMessageW($a.Hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 100; $a.Proc.Refresh(); if ($a.Proc.HasExited) { return } }
    $a.Proc.Kill()
}

$a = Open-App
Write-Host ("before : {0}" -f $a.Id)
New-VirtualDesktop
Start-Sleep -Milliseconds 600
$b = Open-App
Write-Host ("after  : {0}" -f $b.Id)
Write-Host ("createdNewDesktop = {0}" -f ($b.Id -ne $a.Id))
Close-App $a
Close-App $b
Write-Host 'done'