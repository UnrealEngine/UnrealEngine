<#
.SYNOPSIS
    Compiles and executes every VectorVM test bed program with both VM compilers and checks the results.

.DESCRIPTION
    Each TestBed\*.usf program declares how it is run in its header:
        // VVMTEST: -exec=256 [-execparams=...] [-exectol=...] [-execnonfinite]
        // VVMTEST-EXPECT: PASS | MISMATCH | DXC_FAIL | HLSLCC_FAIL <reason>
        // VVMTEST-STRESS: yes            (optional; large programs used for compile-time measurements)
        // VVMTEST-EXPECT-NONFINITE: <N>  (optional; DXC output must report exactly N non-finite constants)
        // VVMTEST-SEEDS: <N>             (optional; run N times with -execseed=1..N, so cbuffer-driven branches see
                                           several generated values; each run is its own result row)
    Programs run as separate VectorVMCompilerTest processes (HLSLcc is not thread safe), NumJobs at a time.
    A program passes when both compilers compile it and the exec comparison result matches VVMTEST-EXPECT.
    repro_*.usf files are skipped unless -IncludeRepros is given.

.PARAMETER Filter
    Wildcard on the file name, e.g. "2*" or "*matrix*". Default: all programs.

.PARAMETER NumJobs
    Programs run at once. Default: processor count.

.PARAMETER Bench
    For VVMTEST-STRESS programs, also time each compiler separately with -bench=<Bench>.

.PARAMETER CsvOut
    Optional CSV with one row per program.

.PARAMETER KeepLogs
    Keep the per-program logs (otherwise they are deleted when every program passes).

.EXAMPLE
    .\run_testbed.ps1
    .\run_testbed.ps1 -Filter "2*" -NumJobs 8
    .\run_testbed.ps1 -Bench 3 -CsvOut D:\testbed.csv
#>

param(
    [string]$Filter   = "*",
    [int]$NumJobs     = [Environment]::ProcessorCount,
    [int]$Bench       = 0,
    [string]$CsvOut   = "",
    [string]$ExePath  = "",
    [switch]$IncludeRepros,
    [switch]$KeepLogs
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path $MyInvocation.MyCommand.Path -Parent
if (-not $ExePath) {
    # Script lives in Engine/Source/Programs/VectorVM/VectorVMCompilerTest/
    $ExePath = Join-Path $ScriptDir "..\..\..\..\Binaries\Win64\VectorVMCompilerTest.exe"
}
$ExePath = [System.IO.Path]::GetFullPath($ExePath)
if (-not (Test-Path $ExePath)) {
    Write-Error "VectorVMCompilerTest.exe not found: $ExePath`nBuild with: Engine\Build\BatchFiles\Build.bat VectorVMCompilerTest Win64 Development"
}

$TestBedDir = Join-Path $ScriptDir "TestBed"
$Files = @(Get-ChildItem -Path $TestBedDir -Filter "*.usf" | Where-Object {
    $_.Name -like "$Filter.usf" -or $_.Name -like $Filter
} | Where-Object { $IncludeRepros -or -not $_.Name.StartsWith("repro_") } | Sort-Object Name)
if ($Files.Count -eq 0) {
    Write-Error "No test bed programs match '$Filter' in $TestBedDir"
}

$LogDir = Join-Path $env:TEMP ("VVMTestBed_" + (Get-Date -Format "yyyyMMdd_HHmmss"))
New-Item -ItemType Directory -Path $LogDir -Force | Out-Null

# ---------------------------------------------------------------------------
# Read each program's header
# ---------------------------------------------------------------------------

$Tests = @(foreach ($File in $Files) {
    $Header = @(Get-Content $File.FullName -TotalCount 40)
    $RunArgs = "-exec=256"
    $Expect  = "PASS"
    $Reason  = ""
    $Stress  = $false
    $NonFinite = $null
    $Seeds = 1
    foreach ($Line in $Header) {
        if ($Line -match '^\s*//\s*VVMTEST:\s*(.*)$') {
            $RunArgs = $Matches[1].Trim()
        }
        elseif ($Line -match '^\s*//\s*VVMTEST-EXPECT:\s*(\S+)\s*(.*)$') {
            $Expect = $Matches[1].Trim().ToUpper()
            $Reason = $Matches[2].Trim()
        }
        elseif ($Line -match '^\s*//\s*VVMTEST-STRESS:\s*yes') {
            $Stress = $true
        }
        elseif ($Line -match '^\s*//\s*VVMTEST-EXPECT-NONFINITE:\s*(\d+)') {
            $NonFinite = [int]$Matches[1]
        }
        elseif ($Line -match '^\s*//\s*VVMTEST-SEEDS:\s*(\d+)') {
            $Seeds = [Math]::Max(1, [int]$Matches[1])
        }
    }
    for ($Seed = 1; $Seed -le $Seeds; ++$Seed) {
        $Suffix = if ($Seeds -gt 1) { "#s$Seed" } else { "" }
        $SeedArgs = if ($Seeds -gt 1) { "$RunArgs -execseed=$Seed" } else { $RunArgs }
        [pscustomobject]@{
            Name    = $File.Name + $Suffix
            Path    = $File.FullName
            RunArgs = $SeedArgs
            Expect  = $Expect
            Reason  = $Reason
            Stress  = $Stress -and $Seed -eq 1
            NonFinite = $NonFinite
            Log     = Join-Path $LogDir ($File.BaseName + $(if ($Seeds -gt 1) { "_s$Seed" } else { "" }) + ".log")
        }
    }
})

Write-Host "Exe       : $ExePath"
Write-Host "Programs  : $($Tests.Count)  (jobs: $NumJobs)"
Write-Host "Logs      : $LogDir"
Write-Host ""

# ---------------------------------------------------------------------------
# Run (NumJobs processes at a time)
# ---------------------------------------------------------------------------

function Start-TestProcess($ArgLine, $Log) {
    return Start-Process -FilePath $ExePath -ArgumentList $ArgLine -RedirectStandardOutput $Log `
        -RedirectStandardError "$Log.err" -NoNewWindow -PassThru
}

$Pending = [System.Collections.Generic.Queue[object]]::new()
foreach ($Test in $Tests) {
    $Pending.Enqueue($Test)
}
$Running = [System.Collections.Generic.List[object]]::new()
$Clock = [System.Diagnostics.Stopwatch]::StartNew()

while ($Pending.Count -gt 0 -or $Running.Count -gt 0) {
    while ($Pending.Count -gt 0 -and $Running.Count -lt $NumJobs) {
        $Test = $Pending.Dequeue()
        $ArgLine = "`"-hlsl=$($Test.Path)`" $($Test.RunArgs)"
        $Running.Add([pscustomobject]@{
            Test    = $Test
            Process = Start-TestProcess $ArgLine $Test.Log
            Watch   = [System.Diagnostics.Stopwatch]::StartNew()
        })
    }
    Start-Sleep -Milliseconds 100
    foreach ($Job in @($Running)) {
        if ($Job.Process.HasExited) {
            $Job.Watch.Stop()
            $Job.Test | Add-Member -NotePropertyName Seconds -NotePropertyValue ([Math]::Round($Job.Watch.Elapsed.TotalSeconds, 1))
            $Running.Remove($Job) | Out-Null
            Write-Host ("  done  {0,-48} {1,7:N1}s" -f $Job.Test.Name, $Job.Test.Seconds)
        }
    }
}

# ---------------------------------------------------------------------------
# Optional per-compiler timing for stress programs
# ---------------------------------------------------------------------------

if ($Bench -gt 0) {
    foreach ($Test in @($Tests | Where-Object { $_.Stress })) {
        foreach ($Path in @("dxc", "hlslcc")) {
            $BenchLog = "$($Test.Log).bench_$Path"
            $Proc = Start-TestProcess "`"-hlsl=$($Test.Path)`" -$Path -bench=$Bench" $BenchLog
            $Proc.WaitForExit()
            $Text = Get-Content $BenchLog -Raw
            $Avg = if ($Text -match 'CompileTime\s*:\s*([\d.]+)\s*ms avg') { [double]$Matches[1] } else { $null }
            $Test | Add-Member -NotePropertyName ("Bench" + $Path) -NotePropertyValue $Avg -Force
        }
    }
}

# ---------------------------------------------------------------------------
# Results
# ---------------------------------------------------------------------------

$Results = @(foreach ($Test in $Tests) {
    $Text = if (Test-Path $Test.Log) { Get-Content $Test.Log -Raw } else { "" }
    if ($null -eq $Text) {
        $Text = ""
    }
    $DxcOk    = $Text -notmatch 'DXC compilation FAILED'
    $HlslccOk = $Text -notmatch 'HLSLcc compilation FAILED'
    $Exec     = if ($Text -match 'Exec result:\s*(\w+)') { $Matches[1] } else { "NONE" }
    $Ops      = if ($Text -match 'NumOps\s+HLSLcc=(\d+)\s+DXC=(\d+)') { "$($Matches[1])/$($Matches[2])" } else { "-" }
    $Times    = if ($Text -match 'CompileTime\s+HLSLcc=([\d.]+) ms\s+DXC=([\d.]+) ms') { @([double]$Matches[1], [double]$Matches[2]) } else { @($null, $null) }
    $Summary  = if ($Text -match 'Exec compare HLSLcc vs DXC:\s*(.*)') { $Matches[1].Trim() } else { "" }
    $Actual   = if (-not $DxcOk) { "DXC_FAIL" } elseif (-not $HlslccOk) { "HLSLCC_FAIL" } elseif ($Exec -eq "PASS") { "PASS" } elseif ($Exec -eq "FAIL") { "MISMATCH" } else { "NO_EXEC" }
    $Ok       = ($Actual -eq $Test.Expect)

    # Non-finite constants reported by the DXC compile (the section before the HLSLcc output).
    if ($null -ne $Test.NonFinite) {
        $DxcSection = if ($Text -match '(?s)DXC / VVM_DXC output(.*?)HLSLcc / VVM_1_0 output') { $Matches[1] } else { $Text }
        $NonFiniteCount = ([regex]::Matches($DxcSection, 'NonFiniteConstant\s*:')).Count
        if ($NonFiniteCount -ne $Test.NonFinite) {
            $Actual = "NONFINITE_$NonFiniteCount"
            $Ok = $false
        }
    }

    [pscustomobject]@{
        Program  = $Test.Name
        Expected = $Test.Expect
        Actual   = $Actual
        Ok       = $Ok
        Ops      = $Ops
        Seconds  = $Test.Seconds
        HlslccMs = $Times[0]
        DxcMs    = $Times[1]
        BenchDxcMs    = if ($Test.PSObject.Properties["Benchdxc"]) { $Test.Benchdxc } else { $null }
        BenchHlslccMs = if ($Test.PSObject.Properties["Benchhlslcc"]) { $Test.Benchhlslcc } else { $null }
        Exec     = $Summary
        Reason   = $Test.Reason
        Log      = $Test.Log
    }
})

Write-Host ""
$Results | Format-Table -AutoSize Program, Expected, Actual, Ok, Ops, HlslccMs, DxcMs, Seconds, BenchHlslccMs, BenchDxcMs | Out-String -Width 220 | Write-Host

$Failed = @($Results | Where-Object { -not $_.Ok })
foreach ($R in $Failed) {
    Write-Host "UNEXPECTED: $($R.Program) expected $($R.Expected), got $($R.Actual)  $($R.Exec)" -ForegroundColor Red
    Write-Host "            log: $($R.Log)"
}

if ($CsvOut) {
    $Results | Export-Csv -Path ([System.IO.Path]::GetFullPath($CsvOut)) -NoTypeInformation
    Write-Host "CSV: $CsvOut"
}

Write-Host ""
Write-Host ("{0} of {1} programs as expected  ({2:N1}s wall)" -f ($Results.Count - $Failed.Count), $Results.Count, $Clock.Elapsed.TotalSeconds)
if ($Failed.Count -eq 0 -and -not $KeepLogs) {
    Remove-Item -Recurse -Force $LogDir
}
exit $Failed.Count
