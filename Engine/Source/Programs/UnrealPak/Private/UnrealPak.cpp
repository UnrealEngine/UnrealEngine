// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UnrealPak.h"
#include "CoreMinimal.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PakFileUtilities.h"
#include "IPlatformFilePak.h"
#include "ProjectUtilities.h"
#include "StudioTelemetry.h"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

IMPLEMENT_PROGRAM_MODULE(UnrealPak, "UnrealPak");

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);

	// Allows this program to accept a project argument on the commandline and use project-specific config
	UE::ProjectUtilities::ParseProjectDirFromCommandline(ArgC, ArgV);

	using namespace UE::MainLoop;

	// add -nopak since we never want to pick up and mount any existing pak files from the project directory
	FContext Context(FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, TEXT("-nopak")));
	FLoop Loop(Context);
	ON_SCOPE_EXIT
	{
		RequestEngineExit(TEXT("UnrealPak Exiting"));
	};
	AddProgramSteps(Loop, { Steps::PluginsPostConfigInit });
	if (!Loop.Init())
	{
		return Context.GetExitCode();
	}

	double StartTime = FPlatformTime::Seconds();

	if (FParse::Param(FCommandLine::Get(), TEXT("Telemetry")))
	{
		// Only start a telemetry session if specified
		FStudioTelemetry::Get().StartSession();
	}
	
	int32 Result = ExecuteUnrealPak(FCommandLine::Get())? 0 : 1;

	FStudioTelemetry::Get().EndSession();

	UE_LOGF(LogPakFile, Display, "UnrealPak executed in %f seconds", FPlatformTime::Seconds() - StartTime);

	if (FParse::Param(FCommandLine::Get(), TEXT("fastexit")))
	{
		FPlatformMisc::RequestExitWithStatus(true, Result);
	}

	GLog->Flush();

	return Result;
}

