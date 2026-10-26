// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataBuildWorkerMain.h"

static FBuildWorkerMainArgsRegistrant BuildWorkerMainArgs(TEXT("-Unattended -ReduceThreadUsage -CpuProfilerTrace -NoCrashReports"), TEXT("*ShaderFormat*+ShaderPreprocessor"));

// Monolithic targets use the main function of DerivedDataBuildWorker.
#if !IS_MONOLITHIC
INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	return BuildWorkerMain(ArgC, ArgV);
}
#endif
