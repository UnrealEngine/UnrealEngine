// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "EngineLoop.h"
#include "EngineLoopConfig.h"
#include "EngineLoopContext.h"
#include "EngineLoopProcessSteps.h"
#include "EngineLoopStep.h"
#include "EngineLoopStepIds.h"

#define UE_API ENGINELOOP_API

// For hosts: the loop, the step ids, and the core and process steps to add to it.
namespace UE::EngineLoop
{

// Publish under Steps::ThreadPools before init to size the pools.
struct FThreadPoolSettings
{
	int32 NumBackgroundThreads = 2;
	// 0 is the platform default.
	uint32 StackSize = 0;
};

// The functions of the core table in EngineLoopSteps.inl.
UE_API void InitTaskGraph(FContext& Context);
UE_API void InitThreadPools(FContext& Context);
UE_API void InitConfigStep(FContext& Context);
UE_API void InitStats(FContext& Context);
UE_API void RunEarlyPluginRegistrations(FContext& Context);
UE_API void BroadcastOnInit(FContext& Context);
UE_API void InitTime(FContext& Context);
UE_API void InitDeterminismStep(FContext& Context);
UE_API void InitFrameLimit(FContext& Context);
UE_API void InitIoThreadPool(FContext& Context);
UE_API void InitCompressionStep(FContext& Context);
UE_API void InitConsoleVariables(FContext& Context);
UE_API void InitErrorHandlingStep(FContext& Context);
UE_API void PrintStartupLogStep(FContext& Context);
UE_API void InitSession(FContext& Context);
UE_API void InitColorList(FContext& Context);
UE_API void StartLogThreadStep(FContext& Context);
UE_API void InitPlatformInitStep(FContext& Context);
UE_API void InitTextLocalization(FContext& Context);
UE_API void RunSmokeTestsStep(FContext& Context);

UE_API void UpdateMemoryStats(FContext& Context);
UE_API void BeginFrame(FContext& Context);
UE_API void UpdateLogFlush(FContext& Context);
UE_API void UpdateTime(FContext& Context);
UE_API void UpdateStats(FContext& Context);
UE_API void UpdateCoreTicker(FContext& Context);
UE_API void UpdateTaskGraph(FContext& Context);
UE_API void EndFrame(FContext& Context);
UE_API void UpdateFrameLimit(FContext& Context);

UE_API void ExitIoDispatcher(FContext& Context);
UE_API void ExitModules(FContext& Context);
UE_API void ExitStats(FContext& Context);
UE_API void ExitThreadPools(FContext& Context);
UE_API void ExitTaskGraph(FContext& Context);
UE_API void ExitConfigStep(FContext& Context);

// Launch runs the functions below from its own init instead of adding the steps that call them.
UE_API void InitDeterminism();
UE_API void InitCompression();
UE_API void InitErrorHandling();
UE_API void PrintStartupLog();
UE_API void StartLogThread();
// Reads whether smoke tests are forced. Running them is FAutomationTestFramework::RunSmokeTests.
UE_API void InitSmokeTests();

} // namespace UE::EngineLoop

#undef UE_API
