[CmdletBinding()]
param([string] $Build = (Join-Path $PSScriptRoot 'build\windows-Release'))

$ErrorActionPreference = 'Stop'
$yardBuild = (Resolve-Path -LiteralPath $Build).Path
$yardCli = Join-Path $yardBuild 'sy.exe'
$yardPlayer = Join-Path $yardBuild 'Game.exe'
$yardServer = Join-Path $yardBuild 'SwitchyardServer.exe'
$yardProof = Join-Path $yardBuild ("Export proof " + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Path $yardProof | Out-Null

function Invoke-SwitchyardTool {
    & $yardCli @args
    if ($LASTEXITCODE -ne 0) { throw "Switchyard command returned $LASTEXITCODE." }
}

$yardSource = Join-Path $yardProof 'Brinehook.syd'
$yardMenu = Join-Path $yardProof 'Brinehook.symenu'
$yardReplay = Join-Path $yardProof 'Brinehook.syreplay'
Invoke-SwitchyardTool sample $yardSource
Invoke-SwitchyardTool menu-sample $yardMenu $yardSource
$yardTrace = Invoke-SwitchyardTool trace $yardSource $yardReplay
if ($yardTrace -notcontains 'Flood tick: 1600') { throw 'The baseline flood did not occur on tick 1600.' }

$yardEdited = Join-Path $yardProof 'Brinehook 12 seconds.syd'
$yardText = [IO.File]::ReadAllText($yardSource)
$yardNewText = $yardText -replace '(?m)^(rules \d+ \d+ \d+) 400 (\d+ \d+)$', '${1} 240 $2'
if ($yardNewText -eq $yardText) { throw 'Could not apply the flood-delay edit.' }
[IO.File]::WriteAllText($yardEdited, $yardNewText)
$yardEditedTrace = Invoke-SwitchyardTool trace $yardEdited
if ($yardEditedTrace -notcontains 'Flood tick: 1440') { throw 'The edited flood did not occur on tick 1440.' }

$yardArchive = Join-Path $yardProof 'Brinehook Windows x64.zip'
$yardExtracted = Join-Path $yardProof 'Brinehook Windows x64'
Invoke-SwitchyardTool zip $yardSource $yardPlayer $yardArchive $yardMenu
Expand-Archive -LiteralPath $yardArchive -DestinationPath $yardExtracted
Invoke-SwitchyardTool menu-check (Join-Path $yardExtracted 'game.symenu')
Invoke-SwitchyardTool verify-replay (Join-Path $yardExtracted 'game.syd') $yardReplay
$yardCheck = Start-Process -FilePath (Join-Path $yardExtracted 'Game.exe') -ArgumentList '--check' -WindowStyle Hidden -Wait -PassThru
if ($yardCheck.ExitCode -ne 0) { throw "The packaged content check returned $($yardCheck.ExitCode)." }

$yardRules = Join-Path $yardProof 'Rules examples'
Invoke-SwitchyardTool rules-examples $yardRules
Invoke-SwitchyardTool rules-world $yardSource (Join-Path $yardRules 'extraction.syrules') $yardReplay
Invoke-SwitchyardTool rules-world $yardSource (Join-Path $yardRules 'territory.syrules') $yardReplay

$yardHill = Join-Path $yardProof 'Signal Hill.syd'
$yardHillMenu = Join-Path $yardProof 'Signal Hill.symenu'
Invoke-SwitchyardTool signal-hill $yardHill
Invoke-SwitchyardTool menu-sample $yardHillMenu $yardHill
Invoke-SwitchyardTool zip $yardHill $yardPlayer (Join-Path $yardProof 'Signal Hill Windows x64.zip') $yardHillMenu
Invoke-SwitchyardTool playtest-kit $yardHill $yardPlayer $yardServer (Join-Path $yardProof 'Signal Hill Coop Kit') $yardHillMenu

$yardBasin = Join-Path $yardProof 'Iron Basin.systrategy'
$yardBasinGame = Join-Path $yardProof 'Iron Basin Windows x64'
Invoke-SwitchyardTool iron-basin-sample $yardBasin
Invoke-SwitchyardTool iron-basin-run $yardBasin
Invoke-SwitchyardTool strategy-kit $yardBasin $yardPlayer $yardBasinGame
$yardBasinCheck = Start-Process -FilePath (Join-Path $yardBasinGame 'Game.exe') -ArgumentList '--check' -WindowStyle Hidden -Wait -PassThru
if ($yardBasinCheck.ExitCode -ne 0) { throw "The strategy content check returned $($yardBasinCheck.ExitCode)." }

Write-Output 'Baseline and edited timings'
Write-Output $yardTrace
Write-Output $yardEditedTrace
Write-Output "Exports, rule fixtures and replay saved in $yardProof"
