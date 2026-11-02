param(
	[string]$EngineDir = $env:UE_ENGINE_DIR,
	[string]$Filter = 'Project.',
	[int]$TimeoutSeconds = 900,
	[string[]]$ExtraArgs = @()
)
# Agent-mode run of this project: no window, no dialogs, bounded, result file printed. Exit code = the run's.
$ErrorActionPreference = 'Stop'
if (-not $EngineDir) { Write-Error 'Pass -EngineDir <engine root> or set UE_ENGINE_DIR.'; exit 2 }
$Editor = Join-Path $EngineDir 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
if (-not (Test-Path $Editor)) { Write-Error "Not found: $Editor (build the editor target first)"; exit 2 }
$Project = (Get-ChildItem -Path (Split-Path $PSScriptRoot -Parent) -Filter *.uproject | Select-Object -First 1).FullName
$Logs = Join-Path (Split-Path $Project -Parent) 'Saved\Logs'
New-Item -ItemType Directory -Force $Logs | Out-Null
$Result = Join-Path $Logs ('tests-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.result.json')
$Arguments = @("`"$Project`"", '-AgentMode', '-nullrhi', "-ExecCmds=`"Automation RunTests $Filter; Quit`"", '-TestExit="Automation Test Queue Empty"',
	"-ExitTimeout=$TimeoutSeconds", '-NoProgressTimeout=300', "-ResultFile=`"$Result`"")
$Arguments += $ExtraArgs
$p = Start-Process -FilePath $Editor -ArgumentList $Arguments -NoNewWindow -PassThru
$null = $p.Handle  # Windows PowerShell 5.1 reports ExitCode only when the handle was opened
$p.WaitForExit()
if (Test-Path $Result) { Get-Content $Result -Raw | Write-Output } else { Write-Output "no result file ($Result)" }
exit $p.ExitCode
