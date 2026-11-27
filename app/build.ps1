# Build the 3dsx + cia with the devkitPro MSYS2 shell (default install: C:\devkitPro).
# Usage:  powershell -ExecutionPolicy Bypass -File build.ps1 [cia|all|clean]
param([string]$Target = "cia")
$bash = "C:\devkitPro\msys2\usr\bin\bash.exe"
if (-not (Test-Path $bash)) {
    Write-Error "devkitPro not found at C:\devkitPro - install it from https://github.com/devkitPro/installer/releases (tick 'Nintendo 3DS')."
    exit 1
}
$p = (Split-Path -Parent $MyInvocation.MyCommand.Path)
$here = "/" + $p.Substring(0, 1).ToLower() + $p.Substring(2).Replace("\", "/")
& $bash -lc "cd '$here' && make $Target"
exit $LASTEXITCODE
