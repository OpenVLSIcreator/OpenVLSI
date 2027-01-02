# The installer, as a person's computer has it: silent install, each program answering with only Windows on PATH, a simulation, a chip, and the uninstall.
#   packaging/windows/installed.ps1 <setup.exe>
param([string]$setup)
$ErrorActionPreference = 'Stop'
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
$env:QT_QPA_PLATFORM = 'offscreen'
$at = "$env:LOCALAPPDATA\Programs\OpenVLSI"
function Must($ok, $what) { if (-not $ok) { throw "FAIL: $what" } else { Write-Host "PASS: $what" } }

$p = Start-Process $setup -ArgumentList '/S' -Wait -PassThru
Must ($p.ExitCode -eq 0 -and (Test-Path "$at\bin\OpenVLSI.exe") -and (Test-Path "$at\uninstall.exe")) 'it installs without an administrator'

$work = Join-Path $env:TEMP 'openvlsi installed'   # (a space on purpose)
New-Item -ItemType Directory -Force $work | Out-Null
Set-Content "$work\rc.cir" "rc`nV1 in 0 PULSE(0 1 0 1n 1n 1u 2u)`nR1 in out 1k`nC1 out 0 100p`n.tran 1n 1u`n.end"
& "$at\bin\treespice.exe" -b "$work\rc.cir" -r "$work\rc.raw" | Out-Null
Must ($LASTEXITCODE -eq 0 -and (Get-Item "$work\rc.raw").Length -gt 1000) 'TreeSPICE simulates'

$ask = @(
  '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"check","version":"1"}}}',
  '{"jsonrpc":"2.0","method":"notifications/initialized"}',
  '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"flow_tools","arguments":{}}}') -join "`n"
$said = $ask | & "$at\bin\openvlsi-mcp.exe" --workspace "$work\w.libs" --headless
Write-Host ($said -join "`n").Substring(0, [Math]::Min(1500, ($said -join "`n").Length))
Must (($said -join '') -match 'openroad.exe' -and ($said -join '') -match 'klayout') 'the commands answer, and know the chip tools that came with it'

$app = Start-Process "$at\bin\OpenVLSI.exe" -ArgumentList "`"$work\app.libs`"" -PassThru
Start-Sleep 12
Must (-not $app.HasExited) 'the app starts and stays'
Stop-Process -Id $app.Id

$p = Start-Process "$at\uninstall.exe" -ArgumentList '/S', "_?=$at" -Wait -PassThru
Must ($p.ExitCode -eq 0 -and -not (Test-Path "$at\bin")) 'it uninstalls'
