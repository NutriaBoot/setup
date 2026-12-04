# Copy a generated platform build (scripts/build-platform.sh) to out/fw/<Name>.
# Usage: scripts/fetch-plat.ps1 -Platform ovmf-x64 -Ui TUI [-Target DEBUG]
param(
  [Parameter(Mandatory = $true)][string]$Platform,
  [Parameter(Mandatory = $true)][string]$Ui,
  [string]$Target = 'DEBUG'
)
$ErrorActionPreference = 'Stop'
$title = (Get-Culture).TextInfo.ToTitleCase(($Platform -replace '-', '_')) -replace '_', ''
$name = "Setup$title$Ui"
$arch = @{ 'ovmf-x64' = 'X64'; 'ovmf-ia32' = 'IA32'; 'armvirt-aarch64' = 'AARCH64' }[$Platform]
& (Join-Path $PSScriptRoot 'fetch-fw.ps1') -Build "$name/${Target}_GCC" -Name "$Platform-$($Ui.ToLower())-$($Target.ToLower())" -Arch $arch
