@echo off
:: audit_parallel.bat - thin wrapper that invokes audit_parallel.ps1
::
:: Usage:
::   audit_parallel.bat -AuditDir <dir> [-NumJobs <N>] [-SlicesPerJob <N>] [-CsvOut <file>]
::                       [-DumpFails <dir>] [-DumpDir <dir>] [-HLSLcc [-Exec]]
::                       [-ExePath <path>]
::
:: Examples:
::   audit_parallel.bat -AuditDir E:\NiagaraAudit -NumJobs 8 -CsvOut E:\results.csv
::   audit_parallel.bat -AuditDir E:\NiagaraAudit -NumJobs 4 -DumpFails E:\fails -HLSLcc
::
:: NumJobs defaults to the number of logical CPU cores when omitted.
::
:: Requires PowerShell 5.1+.  If script execution policy blocks the run,
:: the -ExecutionPolicy Bypass flag below overrides it for this invocation only.

powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0audit_parallel.ps1" %*
exit /b %errorlevel%
