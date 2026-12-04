# Build the PC (TUI) test platform and run the TUI acceptance tests.
# Usage: tests/run-tui.ps1 [-NoBuild]
param([switch]$NoBuild)
$ErrorActionPreference = 'Stop'
$setup = Split-Path $PSScriptRoot -Parent
$ui = Split-Path $setup -Parent
Set-Location $setup
if (-not $NoBuild) {
  wsl -e bash -lc "cd '$(wsl -e wslpath -a ($setup -replace '\\','/'))' && bash scripts/build-platform.sh ovmf-x64 TUI DEBUG --test > /tmp/run-tui-build.log 2>&1 && bash scripts/b.sh TuiPkg/TuiPkg.dsc X64 DEBUG"
  if ($LASTEXITCODE -ne 0) { throw 'build failed (see /tmp/run-tui-build.log in WSL)' }
}
& "$setup\scripts\fetch-plat.ps1" -Platform ovmf-x64 -Ui TUI | Out-Null
& "$setup\scripts\fetch-fw.ps1" -Build OvmfX64/DEBUG_GCC -Name ovmf-x64 | Out-Null
$fw = "$setup\out\fw\ovmf-x64-tui-debug"
$ErrorActionPreference = 'Continue'
$results = @()
$tests = @(
  @{ Name = 'm0_boot'; Cmd = { python "$setup\tests\m0_boot.py" "$setup\out\fw\ovmf-x64" } },
  @{ Name = 'm2_tui_sample'; Cmd = { python "$ui\edk2-tui\tests\m2_tui_sample.py" "$setup\out\fw\ovmf-x64" '\\wsl.localhost\Ubuntu\home\yuma\.cache\edk2-ui-ws\Build\TuiPkg\DEBUG_GCC\X64\TuiSample.efi' } },
  @{ Name = 'm3_form_browser'; Cmd = { python "$setup\tests\m3_form_browser.py" $fw } },
  @{ Name = 'm4_boot_menu'; Cmd = { python "$setup\tests\m4_boot_menu.py" $fw } },
  @{ Name = 'm8_hii'; Cmd = { python "$setup\tests\m8_hii.py" $fw } },
  @{ Name = 'm8_expr'; Cmd = { python "$setup\tests\m8_expr.py" $fw } }
)
foreach ($t in $tests) {
  $out = & $t.Cmd 2>&1 | Out-String
  $pass = $out -match "PASS $($t.Name)"
  $results += [pscustomobject]@{ Test = $t.Name; Result = $(if ($pass) { 'PASS' } else { 'FAIL' }) }
  if (-not $pass) { Write-Host $out }
}
$results | Format-Table -AutoSize
