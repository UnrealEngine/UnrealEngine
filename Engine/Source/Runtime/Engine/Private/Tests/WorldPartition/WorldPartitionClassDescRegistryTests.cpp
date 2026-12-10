// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#include "Engine/StaticMeshActor.h"
#include "HAL/Event.h"
#include "Tasks/Task.h"
#include "WorldPartition/WorldPartitionActorDesc.h"
#include "WorldPartition/WorldPartitionClassDescRegistry.h"
#include <atomic>
#endif

#if WITH_DEV_AUTOMATION_TESTS

#define TEST_NAME_ROOT "System.Engine.WorldPartition.ClassDescRegistry"

#if WITH_EDITOR
struct FWorldPartitionClassDescRegistryTestAccessor
{
	static void RegisterClass(FWorldPartitionClassDescRegistry& InRegistry, UClass* InClass)
	{
		UE::TScopeLock Lock(InRegistry.ClassDescLock);
		InRegistry.RegisterClass(InClass);
	}

	// Replaces the class descriptor of InClassPath with a new one built from the CDO of InClass, as a Blueprint save or compile does
	static void ReplaceClassDescriptor(FWorldPartitionClassDescRegistry& InRegistry, const FTopLevelAssetPath& InClassPath, UClass* InClass)
	{
		UE::TScopeLock Lock(InRegistry.ClassDescLock);
		if (TUniquePtr<FWorldPartitionActorDesc>** ClassDesc = InRegistry.ClassByPath.Find(InClassPath); ClassDesc && *ClassDesc)
		{
			InRegistry.ReplaceClassDescriptor(**ClassDesc, InClass->GetDefaultObject<AActor>()->CreateActorDesc());
		}
	}

	static void UnregisterClass(FWorldPartitionClassDescRegistry& InRegistry, const FTopLevelAssetPath& InClassPath)
	{
		UE::TScopeLock Lock(InRegistry.ClassDescLock);
		if (TUniquePtr<FWorldPartitionActorDesc>** ClassDesc = InRegistry.ClassByPath.Find(InClassPath); ClassDesc && *ClassDesc)
		{
			InRegistry.UnregisterClassDescriptor((*ClassDesc)->Get());
			InRegistry.ParentClassMap.Remove(InClassPath);
		}
	}

	static void GarbageCollectStarted(FWorldPartitionClassDescRegistry& InRegistry)
	{
		InRegistry.OnGarbageCollectStarted();
	}

	static bool IsRetired(FWorldPartitionClassDescRegistry& InRegistry, const FWorldPartitionActorDesc* InClassDesc)
	{
		UE::TScopeLock Lock(InRegistry.ClassDescLock);
		return InRegistry.RetiredClassDescs.ContainsByPredicate([InClassDesc](const TUniquePtr<FWorldPartitionActorDesc>& RetiredClassDesc) { return RetiredClassDesc.Get() == InClassDesc; });
	}

	static int32 GetNumRetired(FWorldPartitionClassDescRegistry& InRegistry)
	{
		UE::TScopeLock Lock(InRegistry.ClassDescLock);
		return InRegistry.RetiredClassDescs.Num();
	}
};
#endif

namespace WorldPartitionTests
{
#if WITH_EDITOR
	// Registry independent of the global one, with the Actor and StaticMeshActor class descriptors registered and no delegates bound
	struct FTestClassDescRegistry : public FWorldPartitionClassDescRegistry
	{
		FTestClassDescRegistry()
		{
			FWorldPartitionClassDescRegistryTestAccessor::RegisterClass(*this, AStaticMeshActor::StaticClass());
		}
	};
#endif

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionClassDescReplaceTest, TEST_NAME_ROOT ".Replace", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FWorldPartitionClassDescReplaceTest::RunTest(const FString& Parameters)
	{
#if WITH_EDITOR
		FTestClassDescRegistry ClassDescRegistry;
		const FTopLevelAssetPath ClassPath(AStaticMeshActor::StaticClass()->GetClassPathName());

		const FWorldPartitionActorDesc* OldClassDesc = ClassDescRegistry.GetClassDescDefault(ClassPath);
		if (!TestNotNull(TEXT("Class descriptor is found"), OldClassDesc))
		{
			return false;
		}

		FWorldPartitionClassDescRegistryTestAccessor::ReplaceClassDescriptor(ClassDescRegistry, ClassPath, AStaticMeshActor::StaticClass());

		const FWorldPartitionActorDesc* NewClassDesc = ClassDescRegistry.GetClassDescDefault(ClassPath);
		TestTrue(TEXT("The registry returns the new descriptor"), NewClassDesc && (NewClassDesc != OldClassDesc));
		TestTrue(TEXT("The replaced descriptor is retired"), FWorldPartitionClassDescRegistryTestAccessor::IsRetired(ClassDescRegistry, OldClassDesc));
		TestEqual(TEXT("The replaced descriptor is still readable"), FTopLevelAssetPath(OldClassDesc->GetActorSoftPath().ToString()), ClassPath);

		ClassDescRegistry.Uninitialize();
		TestEqual(TEXT("Uninitialize frees retired descriptors"), FWorldPartitionClassDescRegistryTestAccessor::GetNumRetired(ClassDescRegistry), 0);
		TestFalse(TEXT("Registry is uninitialized"), ClassDescRegistry.IsInitialized());
#endif
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionClassDescReplaceWhileReadingTest, TEST_NAME_ROOT ".ReplaceWhileReading", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FWorldPartitionClassDescReplaceWhileReadingTest::RunTest(const FString& Parameters)
	{
#if WITH_EDITOR
		FTestClassDescRegistry ClassDescRegistry;
		const FTopLevelAssetPath ClassPath(AStaticMeshActor::StaticClass()->GetClassPathName());
		const FString ExpectedPath = ClassPath.ToString();

		const FWorldPartitionActorDesc* ReadClassDesc = ClassDescRegistry.GetClassDescDefault(ClassPath);
		if (!TestNotNull(TEXT("Class descriptor is found"), ReadClassDesc))
		{
			return false;
		}

		// A worker keeps reading the descriptor it got, as a save worker delta-serializing against it does, while the game thread replaces it.
		// Freed memory often still holds the old data, so without the fix this reliably fails only with ASan or a stomp allocator.
		std::atomic<bool> bStopReading = false;
		std::atomic<int32> NumMismatches = 0;
		FEventRef ReaderStarted;
		UE::Tasks::FTask ReaderTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [ReadClassDesc, &ExpectedPath, &bStopReading, &NumMismatches, &ReaderStarted]()
		{
			ReaderStarted->Trigger();
			while (!bStopReading)
			{
				if (ReadClassDesc->GetActorSoftPath().ToString() != ExpectedPath)
				{
					NumMismatches++;
				}
			}
		});

		TestTrue(TEXT("Reader started"), ReaderStarted->Wait(10000));

		static constexpr int32 NumReplacements = 50;
		for (int32 Index = 0; Index < NumReplacements; ++Index)
		{
			FWorldPartitionClassDescRegistryTestAccessor::ReplaceClassDescriptor(ClassDescRegistry, ClassPath, AStaticMeshActor::StaticClass());
		}

		bStopReading = true;
		ReaderTask.Wait();

		TestEqual(TEXT("The reader always read valid data"), NumMismatches.load(), 0);
		TestTrue(TEXT("The descriptor the reader used is retired"), FWorldPartitionClassDescRegistryTestAccessor::IsRetired(ClassDescRegistry, ReadClassDesc));
		TestEqual(TEXT("Every replaced descriptor is retired"), FWorldPartitionClassDescRegistryTestAccessor::GetNumRetired(ClassDescRegistry), NumReplacements);
#endif
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionClassDescGarbageCollectTest, TEST_NAME_ROOT ".GarbageCollect", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FWorldPartitionClassDescGarbageCollectTest::RunTest(const FString& Parameters)
	{
#if WITH_EDITOR
		FTestClassDescRegistry ClassDescRegistry;
		const FTopLevelAssetPath ClassPath(AStaticMeshActor::StaticClass()->GetClassPathName());

		FWorldPartitionClassDescRegistryTestAccessor::ReplaceClassDescriptor(ClassDescRegistry, ClassPath, AStaticMeshActor::StaticClass());
		FWorldPartitionClassDescRegistryTestAccessor::ReplaceClassDescriptor(ClassDescRegistry, ClassPath, AStaticMeshActor::StaticClass());
		TestEqual(TEXT("Replaced descriptors are retired"), FWorldPartitionClassDescRegistryTestAccessor::GetNumRetired(ClassDescRegistry), 2);

		const FWorldPartitionActorDesc* ClassDesc = ClassDescRegistry.GetClassDescDefault(ClassPath);
		FWorldPartitionClassDescRegistryTestAccessor::GarbageCollectStarted(ClassDescRegistry);
		TestEqual(TEXT("Garbage collection frees retired descriptors"), FWorldPartitionClassDescRegistryTestAccessor::GetNumRetired(ClassDescRegistry), 0);
		TestTrue(TEXT("Garbage collection keeps the registered descriptor"), ClassDescRegistry.GetClassDescDefault(ClassPath) == ClassDesc);
#endif
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionClassDescUnregisterTest, TEST_NAME_ROOT ".Unregister", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FWorldPartitionClassDescUnregisterTest::RunTest(const FString& Parameters)
	{
#if WITH_EDITOR
		FTestClassDescRegistry ClassDescRegistry;
		const FTopLevelAssetPath ClassPath(AStaticMeshActor::StaticClass()->GetClassPathName());

		const FWorldPartitionActorDesc* ClassDesc = ClassDescRegistry.GetClassDescDefault(ClassPath);
		if (!TestNotNull(TEXT("Class descriptor is found"), ClassDesc))
		{
			return false;
		}

		// Unregistering doesn't free the descriptor, so its readers can keep using it
		FWorldPartitionClassDescRegistryTestAccessor::UnregisterClass(ClassDescRegistry, ClassPath);
		TestFalse(TEXT("Unregistered class isn't registered anymore"), ClassDescRegistry.IsRegisteredClass(ClassPath));
		TestEqual(TEXT("Unregistered descriptor is still readable"), FTopLevelAssetPath(ClassDesc->GetActorSoftPath().ToString()), ClassPath);
#endif
		return true;
	}
}

#undef TEST_NAME_ROOT

#endif
