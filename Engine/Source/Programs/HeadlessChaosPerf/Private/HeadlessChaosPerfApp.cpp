// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosPerf/ChaosPerf.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

IMPLEMENT_PROGRAM_MODULE(HeadlessChaosPerf, "HeadlessChaosPerf");

#define LOCTEXT_NAMESPACE "HeadlessChaosPerf"

DEFINE_LOG_CATEGORY(LogChaosPerf);
CSV_DEFINE_CATEGORY(ChaosPerf, true);

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	using namespace UE::MainLoop;

	FContext Context(ArgC, ArgV);
	// Statics such as the sparse delegate listener only skip the object array when exit is requested.
	ON_SCOPE_EXIT { FPlatformMisc::RequestExit(false); };
	FLoop Loop(Context);
	AddProgramSteps(Loop);
	if (!Loop.Init())
	{
		return Context.GetExitCode();
	}
	FModuleManager::Get().StartProcessingNewlyLoadedObjects();

	ChaosPerf::FPerfTestRegistry::Get().RunAll();

	return 0;
}

#undef LOCTEXT_NAMESPACE
