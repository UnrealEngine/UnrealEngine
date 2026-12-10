// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GeometryProcessing.h"

#include "Utils/CommandUtils.h"

#include "CompGeom/ExactPredicates.h"

#include "CoreGlobals.h"
#include "HAL/LowLevelMemTracker.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

DEFINE_LOG_CATEGORY(LogGeometryProcessing);

IMPLEMENT_PROGRAM_MODULE(GeometryProcessing, "GeometryProcessing");


INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	using namespace UE::MainLoop;

	FContext Context(ArgC, ArgV);
	FLoop Loop(Context);
	ON_SCOPE_EXIT
	{
		LLM(FLowLevelMemTracker::Get().UpdateStatsPerFrame());
		RequestEngineExit(TEXT("Exiting"));
	};
	AddProgramSteps(Loop);
	if (!Loop.Init())
	{
		return Context.GetExitCode();
	}

	// Initialize exact predicates (engine does this automatically on module init, but command line doesn't run the module init code)
	UE::Geometry::ExactPredicates::GlobalInit();

	// Run an algorithm as specified via the command line
	bool bSuccess = UE::CommandUtils::FAlgList::Run();

	return (int32)!bSuccess;
}
