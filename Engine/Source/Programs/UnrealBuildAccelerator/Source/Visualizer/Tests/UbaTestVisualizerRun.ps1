# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

param(
    [Parameter(Mandatory=$true)][string]$Trace,
    [Parameter(Mandatory=$true)][string]$Compiler,
    [string]$TestSource = 'UbaTestVisualizerReplay.cpp',
    [switch]$WithWindows,
    [string[]]$TestArguments = @()
)
$ErrorActionPreference = 'Stop'
$project = (Resolve-Path "$PSScriptRoot/../../..").Path
$engine = Join-Path $project '../../..'
if (Test-Path (Join-Path $engine 'Build/BatchFiles/RunUBT.bat')) {
    $engine = (Resolve-Path $engine).Path
} elseif ($env:UBA_ENGINE_ROOT) {
    $engine = (Resolve-Path (Join-Path $env:UBA_ENGINE_ROOT 'Engine')).Path
} else {
    throw 'UBA_ENGINE_ROOT must be set to the directory that contains Engine/'
}
$source = Join-Path $engine 'Source'
$intermediate = Join-Path $project 'Intermediate/Build/Win64/x64/UbaVisualizer/Development'
# -DisableUnity uses the NU intermediate directory in UBT. Prefer its response
# files when newer, so tests exercise the binary just built, not stale unity objects.
$nonUnity = Join-Path $project 'Intermediate/Build/Win64/x64/UbaVisualizerNU/Development'
if ((Test-Path "$nonUnity/UbaVisualizer.exe.rsp") -and
    (!(Test-Path "$intermediate/UbaVisualizer.exe.rsp") -or
     (Get-Item "$nonUnity/UbaVisualizer.exe.rsp").LastWriteTime -gt (Get-Item "$intermediate/UbaVisualizer.exe.rsp").LastWriteTime)) {
    $intermediate = $nonUnity
}
$testName = [IO.Path]::GetFileNameWithoutExtension($TestSource)
$resultDir = Join-Path $project "Saved/Visualizer/$testName"
[void](New-Item -ItemType Directory -Force -Path $resultDir)
$object = Join-Path $resultDir "$testName.obj"
$exe = Join-Path $resultDir "$testName.exe"
# UBT may run actions through the UBA VFS; its response files then use Z:/UEVFS/<root>
# paths that only exist during the build. Map them back to the real directories.
$compileArgs = Get-Content "$intermediate/UbaVisualizer/UbaVisualizer.cpp.obj.rsp"
$linkArgs = Get-Content "$intermediate/UbaVisualizer.exe.rsp"
$usesVfs = [bool]($compileArgs + $linkArgs | Select-String -SimpleMatch 'Z:/UEVFS/' -List)
$vfs = @{}
if ($usesVfs) {
    $msvc = (Resolve-Path "$(Split-Path $Compiler)/../../..").Path
    $vfs['Root'] = Split-Path $engine
    $vfs['UnrealBuildAccelerator'] = $project
    $vfs['UnrealBuildAcceleratorIntermediate'] = Split-Path $intermediate
    $vfs['MSVC'] = $msvc
    $sdkVersion = ($linkArgs | Select-String 'Z:/UEVFS/WinSDK/lib/(10\.[0-9.]+)' | Select-Object -First 1).Matches.Groups[1].Value
    $sdkCandidates = @((Join-Path $msvc "../../Windows Kits/$sdkVersion"), (Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10'))
    $vfs['WinSDK'] = ($sdkCandidates | Where-Object { Test-Path (Join-Path $_ "Lib/$sdkVersion") } | Select-Object -First 1)
    if (!$vfs['WinSDK']) { throw "No Windows SDK $sdkVersion found for Z:/UEVFS/WinSDK" }
}
function Resolve-VfsPaths([string[]]$lines) {
    foreach ($line in $lines) {
        # The trailing slash keeps UnrealBuildAccelerator from matching the start of UnrealBuildAcceleratorIntermediate
        foreach ($key in $vfs.Keys) { $line = $line.Replace("Z:/UEVFS/$key/", (Resolve-Path $vfs[$key]).Path.Replace('\', '/') + '/') }
        $line
    }
}
$compileArgs = Resolve-VfsPaths $compileArgs
# The PCH was built under the VFS paths, so VFS builds compile the forced-include header instead.
$dropPch = if ($usesVfs) { '|^/Yu|^/Fp' } else { '' }
$compileArgs = $compileArgs | Where-Object { $_ -notmatch ('^"[^"]*\.cpp"$|^/Fo|^/experimental:log|^/sourceDependencies' + $dropPch) }
$compileArgs = foreach ($line in $compileArgs) {
    if ($usesVfs -and $line -match '^@"(.*)"$') {
        $nested = Join-Path $resultDir (Split-Path $Matches[1] -Leaf)
        Resolve-VfsPaths (Get-Content $Matches[1]) | Set-Content -LiteralPath $nested
        '@"' + $nested + '"'
    } else { $line }
}
$compileArgs += '"' + (Join-Path $PSScriptRoot $TestSource) + '"'
$compileArgs += '/Fo"' + $object + '"'
$compileRsp = Join-Path $resultDir 'compile.rsp'
# Derived build response files only; production response files and binaries are untouched.
$compileArgs | Set-Content -LiteralPath $compileRsp
$linkArgs = Resolve-VfsPaths $linkArgs | Where-Object { $_ -notmatch '^/rad|^/MANIFEST|^/SUBSYSTEM|^/OUT:|^/PDB:|^/OPT:|UbaVisualizerApp.cpp.obj' }
if (!$WithWindows) { $linkArgs = $linkArgs | Where-Object { $_ -notmatch 'UbaVisualizerWin.cpp.obj' } }
$linkArgs += @('/SUBSYSTEM:CONSOLE', '/MANIFEST:NO', '/OPT:REF', '/OPT:ICF', ('"' + $object + '"'), ('/OUT:"' + $exe + '"'), ('/PDB:"' + (Join-Path $resultDir "$testName.pdb") + '"'))
$linkRsp = Join-Path $resultDir 'link.rsp'
$linkArgs | Set-Content -LiteralPath $linkRsp
$tracePath = (Resolve-Path $Trace).Path
Push-Location $source
try {
    & $Compiler "@$compileRsp"
    if ($LASTEXITCODE) { throw "Regression compile failed: $LASTEXITCODE" }
    # RAD-compressed objects (radcobj.lib on the link line) only load in radlink.
    $linker = if ($linkArgs -match 'radcobj\.lib') { Join-Path $engine 'Extras/rad/Binaries/Win64/radlink.exe' } else { Join-Path (Split-Path $Compiler) 'link.exe' }
    & $linker "@$linkRsp"
    if ($LASTEXITCODE) { throw "Regression link failed: $LASTEXITCODE" }
    & $exe $tracePath @TestArguments
    if ($LASTEXITCODE) { throw "Regression failed: $LASTEXITCODE" }
}
finally { Pop-Location }
