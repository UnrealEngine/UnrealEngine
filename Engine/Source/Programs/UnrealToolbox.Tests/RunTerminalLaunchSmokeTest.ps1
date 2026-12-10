# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
# Convenience entry point only. xUnit owns assertions, timeouts, console control, and cleanup.
# Requires PowerShell 7 and .NET 10. Without -Recorder, run from a Visual Studio developer shell.
param(
    [Parameter(Mandatory)][string]$Helper,
    [string]$Recorder,
    [ValidateSet('Debug', 'Release', 'Development', 'Analyze')][string]$Configuration = 'Development',
    [string]$OutputDirectory = (Join-Path $env:TEMP ('ToolboxTerminalIntegration-' + [guid]::NewGuid().ToString('N'))),
    [switch]$IsolateRuntime
)
$ErrorActionPreference = 'Stop'
if (-not $IsWindows) { throw 'Native terminal integration requires Windows.' }
$Helper = (Resolve-Path -LiteralPath $Helper).Path
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
if (-not $Recorder) {
    $compiler = Get-Command cl.exe -ErrorAction SilentlyContinue
    if (-not $compiler) { throw 'Use a Visual Studio developer shell to compile the native fixture, or supply -Recorder.' }
    $fixtureDirectory = Join-Path $OutputDirectory 'fixture'
    [IO.Directory]::CreateDirectory($fixtureDirectory) | Out-Null
    $Recorder = Join-Path $fixtureDirectory 'TerminalRecorder.exe'
    & $compiler.Source /nologo /EHsc /W4 /std:c++17 (Join-Path $PSScriptRoot 'Fixtures/TerminalRecorder.cpp') "/Fe:$Recorder" "/Fo:$(Join-Path $fixtureDirectory 'TerminalRecorder.obj')" user32.lib
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
$Recorder = (Resolve-Path -LiteralPath $Recorder).Path
$isolation = if ($IsolateRuntime) { '1' } else { '0' }
& dotnet test (Join-Path $PSScriptRoot 'UnrealToolbox.Tests.csproj') -c $Configuration --filter 'Category=TerminalIntegration' `
    --environment "UNREAL_TOOLBOX_TERMINAL_HELPER=$Helper" `
    --environment "UNREAL_TOOLBOX_TERMINAL_RECORDER=$Recorder" `
    --environment "UNREAL_TOOLBOX_TERMINAL_EVIDENCE=$OutputDirectory" `
    --environment "UNREAL_TOOLBOX_TERMINAL_ISOLATE_RUNTIME=$isolation" `
    -- RunConfiguration.TreatNoTestsAsError=true
exit $LASTEXITCODE
