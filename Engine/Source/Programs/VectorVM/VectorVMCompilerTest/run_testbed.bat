@echo off
:: Runs every VectorVM test bed program (TestBed\*.usf) with both VM compilers. See run_testbed.ps1 for options.
::   run_testbed.bat [-Filter <wildcard>] [-NumJobs <N>] [-Bench <N>] [-CsvOut <path>] [-IncludeRepros] [-KeepLogs]
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0run_testbed.ps1" %*
