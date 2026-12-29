[CmdletBinding()]
param(
    [string] $Build = (Join-Path $PSScriptRoot 'build\windows-Release'),
    [string] $Destination = (Join-Path $PSScriptRoot 'build\Studio-Release')
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$buildDir = (Resolve-Path -LiteralPath $Build).Path
$root = (New-Item -ItemType Directory -Force -Path $Destination).FullName
$stage = (New-Item -ItemType Directory -Path (Join-Path $root ('verify-' + [guid]::NewGuid().ToString('N').Substring(0,8)))).FullName
$kit = Join-Path $stage 'kit'
$verify = Join-Path $stage 'Studio'
$export = (New-Item -ItemType Directory -Path (Join-Path $stage 'export')).FullName
$games = Join-Path $stage 'Games'
$yardVsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$yardVs = & $yardVsWhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$cmake = Join-Path $yardVs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
$report = Join-Path $stage 'Verification.txt'
$proofs = (New-Item -ItemType Directory -Path (Join-Path $stage 'Traces')).FullName
$names = @('Sunward Front','The Last Survey','River Charter','Cold Signal','The Meridian Passage','The Beacon Isles','Amber Crossing')
function Confirm-StudioBuild([string]$action) {
    if ($LASTEXITCODE -ne 0) { throw "$action failed ($LASTEXITCODE)." }
}
function Invoke-StudioTrial([string]$binary,[string]$params) {
    $proc=Start-Process -FilePath $binary -ArgumentList $params -WorkingDirectory (Split-Path $binary) -WindowStyle Hidden -PassThru
    if (!$proc.WaitForExit(30000)) { throw "Timeout in $binary $params" }
    if ($proc.ExitCode -ne 0) { throw "Exit code $($proc.ExitCode) in $binary $params" }
}
function Compare-StudioTrial([string]$left,[string]$right,[string]$end) {
    if ((Get-Content -LiteralPath $left -Tail 1) -notmatch $end) {throw "Incomplete playthrough in $left"}
    if ((Get-FileHash -LiteralPath $left).Hash -ne (Get-FileHash -LiteralPath $right).Hash) {throw "Replay mismatch $right"}
}
function Write-StudioReport([string]$entry) {
    Write-Output $entry
    Add-Content -LiteralPath $report -Value $entry -Encoding UTF8
}
Write-StudioReport "Switchyard Studio | Windows x64 | $(Get-Date -Format s)"
& $ctest --test-dir $buildDir -j 3 --output-on-failure | Out-File -Encoding utf8 (Join-Path $stage 'CTest.txt')
Confirm-StudioBuild 'CTest'
Write-StudioReport ((Get-Content (Join-Path $stage 'CTest.txt') | Select-String -Pattern 'tests passed' | Select-Object -Last 1).Line)
& $cmake --install $buildDir --prefix $kit | Out-File -Encoding utf8 (Join-Path $stage 'Install.log')
Confirm-StudioBuild 'Install'
$kitGames = (New-Item -ItemType Directory -Path (Join-Path $kit 'Games')).FullName
for ($i=0;$i -lt 6;$i++) {
    & "$kit\bin\sy.exe" new-game $i (Join-Path $kitGames $names[$i])
    Confirm-StudioBuild "New game $i"
}
& "$kit\bin\syforge.exe" bake "$kit\sdk\bin\forge_templates.dll" amber-crossing (Join-Path $kitGames $names[6])
Confirm-StudioBuild 'Forge template'
$gallery=(New-Item -ItemType Directory -Path "$stage\Gallery").FullName
& "$buildDir\battle_shots.exe" $gallery
Confirm-StudioBuild 'RTS captures'
& "$buildDir\world_shots.exe" $gallery "$kit\proof"
Confirm-StudioBuild 'Studio captures'
Copy-Item -LiteralPath "$PSScriptRoot\gallery\index.html" -Destination $gallery
$files=@(Get-ChildItem -LiteralPath $gallery -Filter '*.png')
if ($files.Count -lt 22){throw 'Missing hero captures'}
$indexText=[IO.File]::ReadAllText("$gallery\index.html")
foreach ($png in $files) {
    $bytes=[IO.File]::ReadAllBytes($png.FullName)
    if (!$indexText.Contains($png.Name) -or [BitConverter]::ToString($bytes,16,8) -ne '00-00-05-A0-00-00-03-84') {throw "Unlisted or incorrect dimensions $png"}
}
Write-StudioReport "$($files.Count) native PNGs, each 1440 x 900, referenced in the gallery."
foreach ($png in $files) { Copy-Item -LiteralPath $png.FullName -Destination "$kit\gallery" }
[System.IO.Compression.ZipFile]::CreateFromDirectory($kit,"$stage\Switchyard-Studio-x64.zip")
[System.IO.Compression.ZipFile]::ExtractToDirectory("$stage\Switchyard-Studio-x64.zip",$verify)
$sy = "$verify\bin\sy.exe"
$editor = "$verify\bin\Switchyard.exe"
foreach ($game in $names) {
    $manifest = "$verify\Games\$game\game.sycampaign"
    & $sy campaign-check $manifest
    Confirm-StudioBuild "Check $game"
    & $sy campaign-export $manifest "$verify\bin\Game.exe" "$export\$game"
    Confirm-StudioBuild "Export $game"
}
[System.IO.Compression.ZipFile]::CreateFromDirectory($export,"$stage\Seven-Games-x64.zip")
[System.IO.Compression.ZipFile]::ExtractToDirectory("$stage\Seven-Games-x64.zip",$games)
$chapterCount=0
for ($i=0;$i -lt $names.Count;$i++) {
    $game=$names[$i]
    $folder="$verify\Games\$game"
    $manifest="$folder\game.sycampaign"
    $player="$games\$game\Game.exe"
    $orders=if ($i -eq 6) { "$verify\sdk\examples\amber.orders" } else { "$verify\proof\$i.orders" }
    $draft="$proofs\$game.studio.txt"
    $shipped="$proofs\$game.game.txt"
    Invoke-StudioTrial $editor ('"{0}" --check' -f $manifest)
    Invoke-StudioTrial $player '--check'
    Invoke-StudioTrial $editor ('"{0}" --game-test "{1}" "{2}"' -f $manifest,$orders,$draft)
    Invoke-StudioTrial $player ('--game-test "{0}" "{1}"' -f $orders,$shipped)
    Compare-StudioTrial $draft $shipped 'campaign=victory'
    $chapters = @((Get-Content $orders) | Where-Object {$_ -match '^level '}).Count
    if (@((Get-Content $draft) | Where-Object {$_ -match '\boutcome=win\b'}).Count -ne $chapters) { throw "Missing win in $game" }
    Write-StudioReport "$game | $chapters chapters | Studio + relocated player identical | $((Get-FileHash $draft).Hash)"
    $chapterCount += $chapters
    if ($i -eq 6) { continue }
    $index = 0
    foreach ($part in [regex]::Matches([IO.File]::ReadAllText($orders),'(?ms)^level (\S+)\r?\n(.*?)^finish\s*$')) {
        $index++
        $level = $part.Groups[1].Value
        $path = "$proofs\$game-$index"
        $standalone="$stage\Level-$i-$index"
        [IO.File]::WriteAllText("$path.orders",$part.Groups[2].Value,[Text.UTF8Encoding]::new($false))
        & $sy export "$folder\$level.syd" "$verify\bin\Game.exe" $standalone
        Confirm-StudioBuild "Single level $game $index"
        Invoke-StudioTrial $editor ('"{0}\{1}.syd" --mission-test "{2}.orders" "{2}.studio.txt"' -f $folder,$level,$path)
        Invoke-StudioTrial "$standalone\Game.exe" ('--mission-test "{0}.orders" "{0}.game.txt"' -f $path)
        Compare-StudioTrial "$path.studio.txt" "$path.game.txt" '\boutcome=win\b'
    }
    if ($index -ne $chapters) {throw "Did not run every level of $game"}
    Write-StudioReport "$game | $index individual F5 command and standalone traces matched"
}
Write-StudioReport "Passed $chapterCount chapter wins across seven projects. Scripted command tests. No live pointer input."
[System.IO.Compression.ZipFile]::CreateFromDirectory($gallery,"$stage\Hero-Shots.zip")
[System.IO.Compression.ZipFile]::CreateFromDirectory("$games\The Meridian Passage","$stage\Meridian-Passage-x64.zip")
foreach($archive in Get-ChildItem -LiteralPath $stage -Filter '*.zip') {
    Write-StudioReport "$($archive.Name) | SHA-256 $((Get-FileHash $archive.FullName).Hash)"
}
Write-Output "Verified release staged at $stage"
