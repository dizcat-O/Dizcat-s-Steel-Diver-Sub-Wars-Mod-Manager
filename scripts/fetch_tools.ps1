# Downloads makerom and bannertool (official GitHub releases) into tools/bin/.
#   powershell -ExecutionPolicy Bypass -File scripts/fetch_tools.ps1
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$tools = Join-Path (Join-Path $root "tools") "bin"
New-Item -ItemType Directory -Force $tools | Out-Null

$items = @(
    @{ Url = "https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v0.19.0/makerom-v0.19.0-win_x86_64.zip"; Dir = "makerom" },
    @{ Url = "https://github.com/carstene1ns/3ds-bannertool/releases/download/1.2.3/bannertool-1.2.3-windows.zip"; Dir = "bannertool" }
)
foreach ($i in $items) {
    $zip = Join-Path $tools ($i.Dir + ".zip")
    Invoke-WebRequest -Uri $i.Url -OutFile $zip
    Expand-Archive -Path $zip -DestinationPath (Join-Path $tools $i.Dir) -Force
    Remove-Item $zip
    Write-Host "ok" $i.Dir
}
