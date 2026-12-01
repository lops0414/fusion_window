# Repro build/run script. ASCII only: Windows PowerShell 5.1 decodes non-ASCII as cp936.
# Run from a shell where vcvars64.bat has been called (cl.exe on PATH).
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
Push-Location $here
try {
    cl /nologo /std:c++20 /EHsc /utf-8 /c /interface /Tp m.cppm /Fo:m.obj
    cl /nologo /std:c++20 /EHsc /utf-8 /reference m.ifc main.cpp m.obj /Fe:probe.exe
    Write-Output '=== MODULE ==='
    .\probe.exe
    cl /nologo /std:c++20 /EHsc /utf-8 control_no_module.cpp /Fe:control.exe
    Write-Output '=== CONTROL (no modules) ==='
    .\control.exe
} finally {
    Pop-Location
}
