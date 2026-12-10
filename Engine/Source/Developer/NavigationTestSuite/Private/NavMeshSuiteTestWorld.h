// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Misc/CoreDelegates.h"
#include "NavMeshTestWorld.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::Navigation::NavMeshTestUtils
{

enum class ESuiteWorldRequest : uint8
{
	/** Reuses the suite world, and builds it only when there is none. */
	Reuse,
	/** Replaces the suite world with a new one, for a test that must observe the world being built. */
	Fresh
};

/**
 * One FNavMeshTestEnvironment for all the tests of one suite, so the suite builds one world instead of one per test.
 * Declare one instance per suite; instances share nothing. The first test that calls Get builds the world, so a test
 * run alone by filter still works. The editor world context keeps the world alive across GC between tests, and this
 * holder keeps only weak pointers, so it never keeps a replaced world alive. When a test outside the suite starts, or
 * the engine exits, the holder drops the environment, which restores every config value Setup changed.
 * A test that changes the world restores it before it ends, or asks for a fresh world.
 */
class FNavMeshSuiteTestWorld
{
public:
	/** InSuitePrefix is the full name prefix of the suite tests, such as "System.Navigation.DebugObserver.". */
	explicit FNavMeshSuiteTestWorld(const TCHAR* InSuitePrefix)
		: SuitePrefix(InSuitePrefix)
	{
	}

	~FNavMeshSuiteTestWorld()
	{
		Teardown();
	}

	FNavMeshSuiteTestWorld(const FNavMeshSuiteTestWorld&) = delete;
	FNavMeshSuiteTestWorld& operator=(const FNavMeshSuiteTestWorld&) = delete;

	/** Returns the suite world, or null after Setup added an error to Test. */
	FNavMeshTestEnvironment* Get(FAutomationTestBase& Test, ESuiteWorldRequest Request = ESuiteWorldRequest::Reuse)
	{
		if (Request == ESuiteWorldRequest::Fresh || !IsUsable())
		{
			Teardown();
			Environment = MakeUnique<FNavMeshTestEnvironment>();
			BindTeardown();
			if (!Environment->Setup(Test))
			{
				Teardown();
				return nullptr;
			}
			World = Environment->World;
			NavMesh = Environment->NavMesh;
		}
		return Environment.Get();
	}

private:
	/** False when anything replaced the editor world or unregistered the navmesh since the world was built. */
	bool IsUsable() const
	{
		const UWorld* const LiveWorld = World.Get();
		const ARecastNavMesh* const LiveNavMesh = NavMesh.Get();
		return Environment.IsValid()
			&& LiveWorld != nullptr
			&& LiveNavMesh != nullptr
			&& LiveNavMesh->IsRegistered()
			&& GEditor != nullptr
			&& GEditor->GetEditorWorldContext().World() == LiveWorld
			&& FNavigationSystem::GetCurrent<UNavigationSystemV1>(LiveWorld) == Environment->NavSys;
	}

	/** Headless runs end with Quit and never stop the test session, so the end of the run is the engine exit. */
	void BindTeardown()
	{
		TestStartHandle = FAutomationTestFramework::Get().OnTestStartEvent.AddRaw(this, &FNavMeshSuiteTestWorld::OnTestStart);
		EnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FNavMeshSuiteTestWorld::Teardown);
	}

	void OnTestStart(FAutomationTestBase* Test)
	{
		if (Test == nullptr || !Test->GetTestFullName().StartsWith(SuitePrefix, ESearchCase::CaseSensitive))
		{
			Teardown();
		}
	}

	/** The world stays the editor world until the next test replaces it, as it did when each test built its own. */
	void Teardown()
	{
		if (TestStartHandle.IsValid())
		{
			FAutomationTestFramework::Get().OnTestStartEvent.Remove(TestStartHandle);
			TestStartHandle.Reset();
		}
		if (EnginePreExitHandle.IsValid())
		{
			FCoreDelegates::OnEnginePreExit.Remove(EnginePreExitHandle);
			EnginePreExitHandle.Reset();
		}
		World.Reset();
		NavMesh.Reset();
		Environment.Reset();
	}

	FString SuitePrefix;
	TUniquePtr<FNavMeshTestEnvironment> Environment;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<ARecastNavMesh> NavMesh;
	FDelegateHandle TestStartHandle;
	FDelegateHandle EnginePreExitHandle;
};

} // namespace UE::Navigation::NavMeshTestUtils

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
