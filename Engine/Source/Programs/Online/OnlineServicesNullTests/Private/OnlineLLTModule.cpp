// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericPlatform/GenericPlatformMisc.h"
#include "Online/OnlineExecHandler.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "TestCommon/Initialization.h"
#include "TestCommon/CoreUObjectUtilities.h"
#include "TestRunner.h"

#include "OnlineCatchHelper.h"

#if ONLINETESTS_REQUIREAPPLICATIONTICK
#include "HAL/PlatformApplicationMisc.h"
#include "Containers/Ticker.h"
#endif

#include <catch2/catch_test_macros.hpp>

#if ONLINETESTS_REQUIREAPPLICATIONTICK
static GenericApplication* GPlatformApplication = nullptr;
static FTSTicker::FDelegateHandle GPlatformApplicationTickHandle;
#endif

void InitializeOnlineTests()
{
#if ONLINETESTS_REQUIREPLATFORMINIT
	extern void PlatformInitializeTests();
	PlatformInitializeTests();
#endif
	SetProjectNameAndDirectory();
	InitAll(true, true);

	UseDefaultPlatformFile();
	FConfigCacheIni::InitializeConfigSystem();
	CleanupCoreUObject();

#if ONLINETESTS_REQUIREAPPLICATIONTICK
	GPlatformApplication = FPlatformApplicationMisc::CreateApplication();
	check(GPlatformApplication);
	GPlatformApplicationTickHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("PlatformApplicationTick"), 0.0f,
		[](float DeltaSeconds)
		{
			GPlatformApplication->Tick(DeltaSeconds);
			return true;
		});
#endif

	FLogSuppressionInterface::Get().ProcessConfigAndCommandLine();
	OnlineTestBase::LoadServiceModules();

	auto GlobalInitalizersPtr = GetGlobalInitalizers();
	ensure(GlobalInitalizersPtr && GlobalInitalizersPtr->Num() > 0);
	if (GlobalInitalizersPtr && GlobalInitalizersPtr->Num() > 0)
	{
		for (const auto& Init : *GlobalInitalizersPtr)
		{
			Init();
		}		
	}	

	// Some Service Modules rely on this broadcast to finish a late initialization. 
	FCoreDelegates::OnFEngineLoopInitComplete.Broadcast();
}

void CleanupOnlineTests()
{
#if ONLINETESTS_REQUIREAPPLICATIONTICK
	FTSTicker::RemoveTicker(GPlatformApplicationTickHandle);
	GPlatformApplicationTickHandle.Reset();
#endif

	CleanupAll();
	OnlineTestBase::UnloadServiceModules();
}

class OnlineTestGlobalSetup
{
public:
	OnlineTestGlobalSetup()
	{
		FTestDelegates::GetGlobalSetup().BindStatic(&InitializeOnlineTests);
		FTestDelegates::GetGlobalTeardown().BindStatic(&CleanupOnlineTests);
	}
} GOnlineTestGlobalSetup;
