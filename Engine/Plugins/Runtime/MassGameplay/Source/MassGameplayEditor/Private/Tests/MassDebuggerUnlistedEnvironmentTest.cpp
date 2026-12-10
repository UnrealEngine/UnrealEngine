// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/Debugger.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_MASSENTITY_DEBUG

#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Mass/EntityManager.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"
#include "Widgets/Docking/SDockTab.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassDebuggerUnlistedEnvironmentTest, "System.Mass.Editor.Debugger.UnlistedEnvironment"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMassDebuggerUnlistedEnvironmentTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("The Mass Debugger window needs Slate; the test is skipped."));
		return true;
	}
	// the window's delegates see entity managers only while a Mass Debugger tab exists; one the test did not open is left open
	const FName DebuggerTabName(TEXT("MassDebugger"));
	const bool bTestOwnsDebuggerWindow = !FGlobalTabmanager::Get()->FindExistingLiveTab(DebuggerTabName).IsValid();
	if (bTestOwnsDebuggerWindow)
	{
		FGlobalTabmanager::Get()->TryInvokeTab(DebuggerTabName);
	}
	if (!FGlobalTabmanager::Get()->FindExistingLiveTab(DebuggerTabName).IsValid())
	{
		AddInfo(TEXT("The Mass Debugger window did not open; the test is skipped."));
		return true;
	}

	// PostInitialize registers the observer processor provider; an ensure reports once per editor session,
	// so a regression shows only in a session where the ensure has not fired yet
	const auto InitializeAndCheck = [this](const TCHAR* What, UObject* Owner)
	{
		const TSharedRef<FMassEntityManager> EntityManager = MakeShareable(new FMassEntityManager(Owner));
		FMassEntityManagerStorageInitParams InitParams;
		InitParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
		EntityManager->Initialize(InitParams);
		EntityManager->PostInitialize();
		const FMassDebugger::FEnvironment* Environment = FMassDebugger::FindEnvironmentForEntityManager(*EntityManager);
		TestTrue(FString::Printf(TEXT("%s registers its observer processor provider"), What)
			, Environment && Environment->ProcessorProviders.Contains(TEXT("Observers")));
		EntityManager->Deinitialize();
	};

	// the trait repository's investigation world is an inactive world
	{
		FTestWorldWrapper InactiveWorld;
		if (TestTrue(TEXT("An inactive world"), InactiveWorld.CreateTestWorld(EWorldType::Inactive)))
		{
			InitializeAndCheck(TEXT("An inactive world's entity manager"), InactiveWorld.GetTestWorld());
		}
	}
	// the observer manager needs an owner; the transient package is in no world
	InitializeAndCheck(TEXT("An entity manager outside any world"), GetTransientPackage());

	if (bTestOwnsDebuggerWindow)
	{
		if (const TSharedPtr<SDockTab> DebuggerTab = FGlobalTabmanager::Get()->FindExistingLiveTab(DebuggerTabName))
		{
			DebuggerTab->RequestCloseTab();
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_MASSENTITY_DEBUG
