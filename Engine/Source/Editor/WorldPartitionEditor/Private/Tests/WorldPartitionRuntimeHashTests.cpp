// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Internationalization/Text.h"
#include "IPropertyRowGenerator.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeHash.h"
#include "WorldPartition/WorldPartitionRuntimeSpatialHash.h"

#define TEST_NAME_ROOT "System.Engine.WorldPartition.RuntimeHash"

namespace WorldPartitionRuntimeHashTests
{
	UWorldPartition* NewPartitionedMap()
	{
		UE::FUnattendedScriptScope UnattendedScriptGuard;
		UWorld* World = GEditor->NewMap(true);
		return World ? World->GetWorldPartition() : nullptr;
	}

	void NewBlankMap()
	{
		UE::FUnattendedScriptScope UnattendedScriptGuard;
		GEditor->NewMap(false);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionDetailsRefreshTest, TEST_NAME_ROOT ".DetailsRefreshOnceForEachRuntimeHashChange", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWorldPartitionDetailsRefreshTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT
	{
		WorldPartitionRuntimeHashTests::NewBlankMap();
	};

	UWorldPartition* WorldPartition = WorldPartitionRuntimeHashTests::NewPartitionedMap();
	if (!TestNotNull(TEXT("World Partition of a new partitioned map"), WorldPartition))
	{
		return false;
	}

	int32 RefreshCount = 0;
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	TSharedRef<IPropertyRowGenerator> RowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	RowGenerator->SetObjects({ WorldPartition });
	RowGenerator->OnRowsRefreshed().AddLambda([&RefreshCount]()
	{
		RefreshCount++;
	});

	// The row generator deletes the customizations it replaces only when it ticks, which doesn't happen during this test
	WorldPartition->SetRuntimeHashClass(UWorldPartitionRuntimeSpatialHash::StaticClass());
	TestEqual(TEXT("Refreshes after the change"), RefreshCount, 1);

	GEditor->UndoTransaction();
	TestEqual(TEXT("Refreshes after undo"), RefreshCount, 2);

	GEditor->RedoTransaction();
	TestEqual(TEXT("Refreshes after redo"), RefreshCount, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionSetRuntimeHashClassWithoutRuntimeHashTest, TEST_NAME_ROOT ".SetRuntimeHashClassRefusesAMissingRuntimeHash", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWorldPartitionSetRuntimeHashClassWithoutRuntimeHashTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT
	{
		WorldPartitionRuntimeHashTests::NewBlankMap();
	};

	UWorldPartition* WorldPartition = WorldPartitionRuntimeHashTests::NewPartitionedMap();
	if (!TestNotNull(TEXT("World Partition of a new partitioned map"), WorldPartition))
	{
		return false;
	}

	UWorldPartitionRuntimeHash* RuntimeHash = WorldPartition->RuntimeHash;
	WorldPartition->RuntimeHash = nullptr;
	ON_SCOPE_EXIT
	{
		WorldPartition->RuntimeHash = RuntimeHash;
	};

	FText Reason;
	TestFalse(TEXT("A World Partition without a runtime hash can't convert it"), WorldPartition->CanSetRuntimeHashClass(UWorldPartitionRuntimeSpatialHash::StaticClass(), Reason));
	TestFalse(TEXT("The refusal has a reason"), Reason.IsEmpty());

	WorldPartition->SetRuntimeHashClass(UWorldPartitionRuntimeSpatialHash::StaticClass());
	TestNull(TEXT("Runtime hash after SetRuntimeHashClass"), WorldPartition->RuntimeHash.Get());
	return true;
}

#undef TEST_NAME_ROOT

#endif
