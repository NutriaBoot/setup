# Copy build results from the WSL build workspace into out/fw/<name> for QEMU on Windows.
# Usage: scripts/fetch-fw.ps1 -Build OvmfX64/DEBUG_GCC -Name ovmf-x64 [-Arch X64] [-Extra a.efi,b.efi]
param(
  [Parameter(Mandatory = $true)][string]$Build,
  [Parameter(Mandatory = $true)][string]$Name,
  [string]$Arch = 'X64',
  [string[]]$Extra = @()
)
$ErrorActionPreference = 'Stop'
$ws = (wsl -e bash -lc 'echo ${EDK2_UI_WORKSPACE:-$HOME/.cache/edk2-ui-ws}').Trim()
$distro = (wsl -l -q | Where-Object { $_.Trim() -ne '' } | Select-Object -First 1).Trim() -replace "`0", ''
$src = "\\wsl.localhost\$distro" + ($ws -replace '/', '\') + "\Build\" + ($Build -replace '/', '\')
$dst = Join-Path (Split-Path $PSScriptRoot -Parent) "out\fw\$Name"
New-Item -ItemType Directory -Force $dst | Out-Null
Get-ChildItem "$src\FV\*.fd" | Copy-Item -Destination $dst
$efi = @('Shell.efi') + $Extra
foreach ($e in $efi) {
  $p = Join-Path "$src\$Arch" $e
  if (Test-Path $p) { Copy-Item $p $dst }
}
Get-ChildItem $dst | Select-Object Name, Length
