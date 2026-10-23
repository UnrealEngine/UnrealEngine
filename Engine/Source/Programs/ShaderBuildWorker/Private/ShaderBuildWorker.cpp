// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

DERIVEDDATABUILDWORKER_API extern int32 BuildWorkerMain(int32 ArgC, TCHAR* ArgV[], const TCHAR* ExtraArgs, const TCHAR* LoadModules);

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	return BuildWorkerMain(ArgC, ArgV, TEXT("-Unattended -ReduceThreadUsage -CpuProfilerTrace -NoCrashReports"), TEXT("*ShaderFormat*+ShaderPreprocessor"));
}
