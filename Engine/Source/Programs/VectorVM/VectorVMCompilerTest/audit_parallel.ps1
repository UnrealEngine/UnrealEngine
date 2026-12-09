#Requires -Version 5.1
<#
.SYNOPSIS
    Runs VectorVMCompilerTest -audit in parallel across multiple processes.

.DESCRIPTION
    Splits the .usf file list into NumJobs * SlicesPerJob contiguous slices and runs them
    through a queue that keeps NumJobs VectorVMCompilerTest processes busy, starting the
    next slice as each one finishes. Small slices keep one slow script (e.g. a 20 minute
    HLSLcc compile) from holding a large share of the work while other cores sit idle.
    Then merges the per-slice CSV files, in slice order, into a single output and prints
    a combined pass/fail summary.

    The sort order used here (Sort-Object FullName, case-insensitive) matches the
    TArray<FString>::Sort() in RunAuditMode, so each file appears in exactly one slice.

.PARAMETER AuditDir
    Directory produced by NiagaraDumpBytecodeCommandlet -HLSL.  Searched recursively
    for *.usf files.

.PARAMETER NumJobs
    Number of processes to run at once.  Defaults to the logical CPU count.

.PARAMETER SlicesPerJob
    Slices per job (default 6), so the list is split into NumJobs * SlicesPerJob slices.
    Each slice is a separate process, so very small slices pay more startup time.

.PARAMETER CsvOut
    Optional path for the merged CSV output.

.PARAMETER DumpFails
    Optional directory for -dumpfails= (passed through to each job).

.PARAMETER DumpDir
    Optional directory for -dump= (passed through to each job).

.PARAMETER HLSLcc
    If set, also runs the HLSLcc path (-hlslcc) in each job.

.PARAMETER Exec
    If set (requires -HLSLcc), also executes both compilations on the VM and compares their outputs (-exec); adds
    Exec_* columns to the CSV.

.PARAMETER ModuleCsv
    If set, also writes optimized DXC ops per Niagara module (stat scope) to this CSV: Script,ScopeIdx,Module,Ops.

.PARAMETER ExtraArgs
    Extra VectorVMCompilerTest arguments passed to every job, e.g. "-execseed=2".

.PARAMETER ExePath
    Path to VectorVMCompilerTest.exe.  Defaults to Win64 development build relative
    to this script's location.

.EXAMPLE
    .\audit_parallel.ps1 -AuditDir E:\NiagaraAudit -NumJobs 8 -CsvOut E:\audit_results.csv

.EXAMPLE
    .\audit_parallel.ps1 -AuditDir E:\NiagaraAudit -NumJobs 4 -DumpFails E:\fails -HLSLcc
#>

param(
    [Parameter(Mandatory = $true)]
    [string]$AuditDir,

    [Parameter(Mandatory = $false)]
    [int]$NumJobs = [Environment]::ProcessorCount,

    [int]$SlicesPerJob = 6,

    [string]$CsvOut      = "",
    [string]$DumpFails   = "",
    [string]$DumpDir     = "",
    [switch]$HLSLcc,
    [switch]$Exec,
    [string]$ModuleCsv   = "",
    [string]$ExtraArgs   = "",
    [string]$ExePath     = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# ---------------------------------------------------------------------------
# Locate the executable
# ---------------------------------------------------------------------------

if (-not $ExePath) {
    $ScriptDir = Split-Path $MyInvocation.MyCommand.Path -Parent
    # Script lives in Engine/Source/Programs/VectorVM/VectorVMCompilerTest/
    # Exe lives in Engine/Binaries/Win64/
    $ExePath = Join-Path $ScriptDir "..\..\..\..\Binaries\Win64\VectorVMCompilerTest.exe"
}
$ExePath = [System.IO.Path]::GetFullPath($ExePath)

if (-not (Test-Path $ExePath)) {
    Write-Error "VectorVMCompilerTest.exe not found: $ExePath`nBuild with: Engine\Build\BatchFiles\Build.bat VectorVMCompilerTest Win64 Development"
    exit 1
}

# ---------------------------------------------------------------------------
# Count files (must match FindFilesRecursive + TArray::Sort in RunAuditMode)
# ---------------------------------------------------------------------------

$AuditDir = [System.IO.Path]::GetFullPath($AuditDir).TrimEnd('\', '/')
if (-not (Test-Path $AuditDir -PathType Container)) {
    Write-Error "Audit directory not found: $AuditDir"
    exit 1
}

Write-Host "Counting .usf files under $AuditDir ..."
$Files = @(Get-ChildItem -Path $AuditDir -Recurse -Filter "*.usf" |
         Sort-Object { $_.FullName.ToLower() })
$Total = $Files.Count

if ($Total -eq 0) {
    Write-Error "No .usf files found.  Run NiagaraDumpBytecodeCommandlet -HLSL first."
    exit 1
}

$NumJobs   = [Math]::Min($NumJobs, $Total)
$NumSlices = [Math]::Min($Total, $NumJobs * [Math]::Max(1, $SlicesPerJob))
Write-Host "Total scripts : $Total"
Write-Host "Jobs          : $NumJobs"
Write-Host "Slices        : $NumSlices"
Write-Host "Exe           : $ExePath"
Write-Host ""

# ---------------------------------------------------------------------------
# Compute slices
# ---------------------------------------------------------------------------

$SliceSize = [Math]::Ceiling($Total / $NumSlices)

# Temp directory for per-slice CSVs and logs
$TempDir = Join-Path $env:TEMP ("VVMCompilerTest_" + (Get-Date -Format "yyyyMMdd_HHmmss"))
New-Item -ItemType Directory -Path $TempDir -Force | Out-Null

$Slices = [System.Collections.Generic.List[hashtable]]::new()
for ($i = 0; $i -lt $NumSlices; $i++) {
    $Start = $i * $SliceSize
    $Count = [Math]::Min($SliceSize, $Total - $Start)
    if ($Count -le 0) { break }
    $Slices.Add(@{
        Index   = $i
        Start   = $Start
        Count   = $Count
        TempCsv = Join-Path $TempDir "slice_$i.csv"
        TempModuleCsv = Join-Path $TempDir "modules_$i.csv"
        TempLog = Join-Path $TempDir "slice_$i.log"
    })
}

# ---------------------------------------------------------------------------
# Run slices through a queue, NumJobs at a time
# ---------------------------------------------------------------------------

function Start-Slice($Slice) {
    $ArgList = @(
        "-audit=`"$AuditDir`"",
        "-range=$($Slice.Start),$($Slice.Count)",
        "-csv=`"$($Slice.TempCsv)`""
    )
    if ($HLSLcc)   { $ArgList += "-hlslcc" }
    if ($Exec)     { $ArgList += "-exec" }
    if ($DumpDir)  { $ArgList += "-dump=`"$DumpDir`"" }
    if ($DumpFails){ $ArgList += "-dumpfails=`"$DumpFails`"" }
    if ($ModuleCsv){ $ArgList += "-modulecsv=`"$($Slice.TempModuleCsv)`"" }
    if ($ExtraArgs){ $ArgList += $ExtraArgs }

    $Slice.Process = Start-Process `
        -FilePath               $ExePath `
        -ArgumentList           ($ArgList -join " ") `
        -RedirectStandardOutput $Slice.TempLog `
        -NoNewWindow `
        -PassThru
}

Write-Host "Logs          : $TempDir"
Write-Host ""

# Note: Start-Process -RedirectStandardOutput returns a process whose ExitCode can be null in PS 5.1, so status is
# determined from the CSV data after the merge.
$Clock    = [System.Diagnostics.Stopwatch]::StartNew()
$Next     = 0
$Running  = [System.Collections.Generic.List[hashtable]]::new()
$Finished = 0
while ($Finished -lt $Slices.Count) {
    while ($Running.Count -lt $NumJobs -and $Next -lt $Slices.Count) {
        Start-Slice $Slices[$Next]
        $Running.Add($Slices[$Next])
        $Next++
    }
    $Done = @($Running | Where-Object { $_.Process.HasExited })
    foreach ($Slice in $Done) {
        [void]$Running.Remove($Slice)
        $Finished++
    }
    if ($Done.Count -gt 0) {
        Write-Host ("  {0}/{1} slices done, {2} running  ({3:N0}s)" -f $Finished, $Slices.Count, $Running.Count, $Clock.Elapsed.TotalSeconds)
    }
    else {
        Start-Sleep -Milliseconds 500
    }
}

# ---------------------------------------------------------------------------
# Merge CSV slices
# ---------------------------------------------------------------------------

$MergedRows = [System.Collections.Generic.List[string]]::new()
$HeaderWritten = $false
$MissingSlices = 0

foreach ($Slice in $Slices) {
    if (-not (Test-Path $Slice.TempCsv)) {
        Write-Warning "Slice $($Slice.Index) produced no CSV: $($Slice.TempCsv)  log: $($Slice.TempLog)"
        $MissingSlices++
        continue
    }
    $Lines = @(Get-Content $Slice.TempCsv)
    if ($Lines.Count -eq 0) { continue }

    if (-not $HeaderWritten) {
        $MergedRows.Add($Lines[0])   # header
        $HeaderWritten = $true
    }
    if ($Lines.Count -gt 1) {
        $MergedRows.AddRange([string[]]$Lines[1..($Lines.Count - 1)])
    }
}

# Merge the per-module slices
if ($ModuleCsv) {
    $ModuleRows = [System.Collections.Generic.List[string]]::new()
    foreach ($Slice in $Slices) {
        if (-not (Test-Path $Slice.TempModuleCsv)) {
            Write-Warning "Slice $($Slice.Index) produced no module CSV: $($Slice.TempModuleCsv)"
            continue
        }
        $Lines = @(Get-Content $Slice.TempModuleCsv)
        if ($Lines.Count -eq 0) { continue }
        if ($ModuleRows.Count -eq 0) { $ModuleRows.Add($Lines[0]) }
        if ($Lines.Count -gt 1) { $ModuleRows.AddRange([string[]]$Lines[1..($Lines.Count - 1)]) }
    }
    $ModuleCsv = [System.IO.Path]::GetFullPath($ModuleCsv)
    $ModuleRows | Set-Content $ModuleCsv -Encoding UTF8
    Write-Host "Module CSV: $ModuleCsv"
}

# Write merged CSV if requested
if ($CsvOut) {
    $CsvOut = [System.IO.Path]::GetFullPath($CsvOut)
    $MergedRows | Set-Content $CsvOut -Encoding UTF8
    Write-Host ""
    Write-Host "Merged CSV: $CsvOut"
}

# ---------------------------------------------------------------------------
# Summary from merged data
# ---------------------------------------------------------------------------

$DataRows = @(if ($MergedRows.Count -gt 1) { $MergedRows[1..($MergedRows.Count - 1)] } else { @() })

$TotalProcessed = $DataRows.Count
$DXCPass        = 0
$DXCFail        = 0
$HLSLccPass     = 0
$HLSLccFail     = 0

foreach ($Row in $DataRows) {
    $Fields = $Row -split ','
    # CSV columns (0-indexed):
    #   0=Script, 1=DXC_Pass, 2=DXC_NumOps, 3=DXC_MaxTempRegs,
    #   4=DXC_InternalConsts, 5=DXC_FunctionCount, 6=DXC_TimeMs, 7=DXC_Error
    #   [if -hlslcc: 8=HLSLcc_Pass ... 14=HLSLcc_Error]
    if ($Fields.Count -ge 2) {
        if ($Fields[1] -eq '1') { $DXCPass++ } else { $DXCFail++ }
    }
    if ($HLSLcc -and $Fields.Count -ge 9) {
        # Column index 8 = HLSLcc_Pass (0-indexed)
        if ($Fields[8] -eq '1') { $HLSLccPass++ } else { $HLSLccFail++ }
    }
}

Write-Host ""
Write-Host "========================================"
Write-Host "  Audit Summary (all jobs merged)"
Write-Host "========================================"
Write-Host "  Total processed : $TotalProcessed  (of $Total found)"
Write-Host "  DXC  passed     : $DXCPass"
Write-Host "  DXC  failed     : $DXCFail"
if ($HLSLcc) {
    Write-Host "  HLSLcc passed   : $HLSLccPass"
    Write-Host "  HLSLcc failed   : $HLSLccFail"
}
Write-Host ""
if ($DXCFail -eq 0) {
    Write-Host "Result: ALL SCRIPTS PASSED DXC COMPILATION"
} else {
    Write-Host "Result: $DXCFail SCRIPT(S) FAILED DXC COMPILATION"

    # List failures from merged CSV
    Write-Host ""
    Write-Host "  DXC failures:"
    foreach ($Row in $DataRows) {
        $Fields = $Row -split ','
        if ($Fields.Count -ge 2 -and $Fields[1] -eq '0') {
            $FailScript = $Fields[0] -replace '"', ''
            $FailError  = if ($Fields.Count -ge 8) { $Fields[7] -replace '"', '' } else { '' }
            Write-Host "    FAIL  $FailScript"
            if ($FailError) { Write-Host "          $FailError" }
        }
    }
}
# A slice that crashed or wrote no CSV drops its scripts from the merge, so a short count fails the audit.
$Unprocessed = $Total - $TotalProcessed
if ($MissingSlices -gt 0 -or $Unprocessed -ne 0) {
    Write-Host ""
    Write-Host "Result: $TotalProcessed of $Total scripts processed ($MissingSlices slice(s) wrote no CSV)"
}

# Execution mismatches and errors fail the audit too (SKIP does not).
$ExecProblems = 0
if ($MergedRows.Count -gt 1 -and $MergedRows[0] -match 'Exec_Status') {
    foreach ($Rec in ($MergedRows | ConvertFrom-Csv)) {
        if ($Rec.Exec_Status -eq 'MISMATCH' -or $Rec.Exec_Status -eq 'ERROR') {
            if ($ExecProblems -eq 0) {
                Write-Host ""
                Write-Host "  Execution problems:"
            }
            $ExecProblems++
            Write-Host "    EXEC  $($Rec.Script)  $($Rec.Exec_Status)  $($Rec.Exec_Detail)"
        }
    }
    Write-Host "  Execution problems: $ExecProblems"
}

# Optimizer and verifier problems also fail the audit (VectorVMCompilerTest exits 1 for them, but the slice exit codes
# are not reliable in PS 5.1, so read them from the merged CSV). ConvertFrom-Csv handles quoted errors with commas.
$OptProblems = 0
if ($MergedRows.Count -gt 1 -and $MergedRows[0] -match 'Opt_Status') {
    $BadStatus = @('WORSE', 'MIXED', 'UNCOMPARED', 'NOT_OPTIMIZED', 'FREEZE_FAILED')
    foreach ($Rec in ($MergedRows | ConvertFrom-Csv)) {
        $HLSLccVerify = if ($HLSLcc) { $Rec.HLSLcc_OptimizerVerify } else { '' }
        $VerifyErrors = @(@($Rec.Opt_OptimizerVerify, $Rec.Opt_ProgramVerify, $HLSLccVerify) | Where-Object { $_ })
        if ($BadStatus -contains $Rec.Opt_Status -or $VerifyErrors.Count -gt 0) {
            if ($OptProblems -eq 0) {
                Write-Host ""
                Write-Host "  Optimizer / verifier problems:"
            }
            $OptProblems++
            Write-Host "    OPT  $($Rec.Script)  $($Rec.Opt_Status)  $(@(@($Rec.Opt_Detail) + $VerifyErrors | Where-Object { $_ }) -join ' | ')"
        }
    }
    Write-Host "  Optimizer / verifier problems: $OptProblems"
}

# Cleanup temp dir
Remove-Item -Recurse -Force $TempDir

$ExitCode = if ($DXCFail -gt 0 -or $OptProblems -gt 0 -or $ExecProblems -gt 0 -or $MissingSlices -gt 0 -or $Unprocessed -ne 0) { 1 } else { 0 }
exit $ExitCode
