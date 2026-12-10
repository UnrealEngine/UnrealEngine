// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DsymExporterApp.h"

#include "CoreMinimal.h"
#include "HAL/ExceptionHandling.h"
#include "HAL/PlatformCrashContext.h"
#include "Modules/ModuleManager.h"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

IMPLEMENT_PROGRAM_MODULE( DsymExporter, "DsymExporter" )

 // Main entry point to the application
INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	using namespace UE::MainLoop;

	FPlatformMisc::SetGracefulTerminationHandler();
	FPlatformCrashContext::SetHandler(nullptr);

	FContext Context( ArgC, ArgV );
	FLoop Loop( Context );
	AddProgramSteps( Loop );
	if ( !Loop.Init() )
	{
		return Context.GetExitCode();
	}

	return RunDsymExporter( ArgC, ArgV );
}
