// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DerivedDataBuildWorkerMain.h"

static FBuildWorkerMainArgsRegistrant BuildWorkerMainArgs(TEXT("-Unattended -CpuProfilerTrace -NoCrashReports"), TEXT("*ShaderFormat*+ShaderPreprocessor"));

// Monolithic targets use the main function of DerivedDataBuildWorker.
#if !IS_MONOLITHIC
INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	return BuildWorkerMain(ArgC, ArgV);
}
#endif
