// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMesh.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "AutoRTFM/Testing.h"
#include "Misc/QueuedThreadPool.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshCompiler.h"
#endif
#include "UObject/UObjectGlobals.h"

TEST_CASE_NAMED(FAutoRTFMStaticMeshMaterialsInfoCacheTests, "AutoRTFM.StaticMesh.MaterialsInfoCache", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	UStaticMesh* StaticMesh = NewObject<UStaticMesh>(GetTransientPackage());

	CHECK(StaticMesh->GetCopyOfStaticMaterialsInfo().IsEmpty());

	TArray<FStaticMaterial> Materials;
	Materials.Emplace(nullptr, TEXT("AutoRTFMMaterialSlot"));
	StaticMesh->SetStaticMaterials(Materials);

	const TArray<FStaticMaterialMinimalInfo> MaterialsInfo = StaticMesh->GetCopyOfStaticMaterialsInfo();
	REQUIRE(MaterialsInfo.Num() == 1);
	CHECK(MaterialsInfo[0].MaterialSlotName == TEXT("AutoRTFMMaterialSlot"));
	CHECK(MaterialsInfo[0].MaterialObjectPath.IsEmpty());
}

#if WITH_EDITOR
namespace
{
	AUTORTFM_DISABLE UStaticMesh* CreateCompletedStaticMesh()
	{
		UStaticMesh* StaticMesh = NewObject<UStaticMesh>(GetTransientPackage());
		StaticMesh->AsyncTask = MakeUnique<FStaticMeshAsyncBuildTask>(StaticMesh, TUniquePtr<FStaticMeshBuildContext>());
		StaticMesh->AsyncTask->StartSynchronousTask();
		return StaticMesh;
	}

	AUTORTFM_DISABLE void AddNaniteAssemblyDependency(UStaticMesh* DependentMesh, UStaticMesh* DependencyMesh)
	{
		FMeshNaniteSettings& NaniteSettings = DependentMesh->GetNaniteSettings();
		NaniteSettings.bEnabled = true;
		NaniteSettings.NaniteAssemblyData.Parts.AddDefaulted_GetRef().MeshObjectPath = FSoftObjectPath(DependencyMesh);
		NaniteSettings.NaniteAssemblyData.Nodes.AddDefaulted_GetRef().PartIndex = 0;
		DependentMesh->RecacheNaniteAssemblyReferences(false);

		REQUIRE(DependentMesh->GetCachedNaniteAssemblyReferences().Num() == 1);
		CHECK(DependentMesh->GetCachedNaniteAssemblyReferences()[0] == DependencyMesh);
	}
}

TEST_CASE_NAMED(FAutoRTFMStaticMeshFinishCompilationRetryTests, "AutoRTFM.StaticMesh.FinishCompilation.Retry", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext]")
{
	FStaticMeshCompilingManager& CompilingManager = FStaticMeshCompilingManager::Get();
	const int32 InitialPendingMeshCount = CompilingManager.GetNumRemainingMeshes();

	// The mesh and its already-complete task are fixtures, so they survive the cascading rollback.
	UStaticMesh* StaticMesh = CreateCompletedStaticMesh();
	CompilingManager.AddStaticMeshes({ StaticMesh });

	ON_SCOPE_EXIT
	{
		if (StaticMesh->AsyncTask.IsValid())
		{
			CompilingManager.FinishCompilation({ StaticMesh });
		}
		CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount);
	};

	CHECK(StaticMesh->AsyncTask->IsDone());
	CHECK(StaticMesh->IsCompiling());
	CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount + 1);

	int32 AttemptCount = 0;

	// An explicit root transaction is required: FinishCompilation's retry handler retries its root.
	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::Open([&]
		{
			++AttemptCount;
		});

		if (AttemptCount == 1)
		{
			CHECK(StaticMesh->IsCompiling());
			CompilingManager.FinishCompilation({ StaticMesh });
		}
		else if (AttemptCount == 2)
		{
			// The production OnRetry callback completed the fixture before retrying us.
			CHECK(!StaticMesh->IsCompiling());
			CompilingManager.FinishCompilation({ StaticMesh });
		}
		else
		{
			// Keep a broken retry handler from spinning this test indefinitely.
			AutoRTFM::CascadingAbortTransaction();
		}
	});

	CHECK(AttemptCount == 2);
	CHECK(!StaticMesh->IsCompiling());
	CHECK(!StaticMesh->AsyncTask.IsValid());
	CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount);
}

TEST_CASE_NAMED(FAutoRTFMStaticMeshFinishCompilationIncludeDependentRetryTests, "AutoRTFM.StaticMesh.FinishCompilation.IncludeDependentMeshes.Retry", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext]")
{
	FStaticMeshCompilingManager& CompilingManager = FStaticMeshCompilingManager::Get();
	const int32 InitialPendingMeshCount = CompilingManager.GetNumRemainingMeshes();
	UStaticMesh* StaticMesh = CreateCompletedStaticMesh();
	CompilingManager.AddStaticMeshes({ StaticMesh });

	ON_SCOPE_EXIT
	{
		if (StaticMesh->AsyncTask.IsValid())
		{
			CompilingManager.FinishCompilation({ StaticMesh });
		}
		CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount);
	};

	FStaticMeshCompilingManager::FFinishCompilationOptions Options;
	Options.bIncludeDependentMeshes = true;
	int32 AttemptCount = 0;

	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::Open([&] { ++AttemptCount; });
		if (AttemptCount <= 2)
		{
			CompilingManager.FinishCompilation({ StaticMesh }, Options);
		}
		else
		{
			AutoRTFM::CascadingAbortTransaction();
		}
	});

	CHECK(AttemptCount == 2);
	CHECK(!StaticMesh->AsyncTask.IsValid());
}

TEST_CASE_NAMED(FAutoRTFMStaticMeshFinishCompilationIncludeDependentNoWorkTests, "AutoRTFM.StaticMesh.FinishCompilation.IncludeDependentMeshes.NoWork", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext]")
{
	FStaticMeshCompilingManager& CompilingManager = FStaticMeshCompilingManager::Get();
	const int32 InitialPendingMeshCount = CompilingManager.GetNumRemainingMeshes();
	UStaticMesh* CompleteMesh = NewObject<UStaticMesh>(GetTransientPackage());
	FStaticMeshCompilingManager::FFinishCompilationOptions Options;
	Options.bIncludeDependentMeshes = true;
	int32 AttemptCount = 0;

	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::Open([&] { ++AttemptCount; });
		if (AttemptCount == 1)
		{
			// A completed mesh with no registered dependents must not schedule a pointless retry.
			CompilingManager.FinishCompilation({ CompleteMesh }, Options);
		}
		else
		{
			AutoRTFM::CascadingAbortTransaction();
		}
	});

	CHECK(AttemptCount == 1);

	TArray<UStaticMesh*> EmptyMeshes;
	int32 EmptyInputAttemptCount = 0;
	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::Open([&] { ++EmptyInputAttemptCount; });
		if (EmptyInputAttemptCount == 1)
		{
			// Including dependents with no input has no work and must not retry.
			CompilingManager.FinishCompilation(EmptyMeshes, Options);
		}
		else
		{
			AutoRTFM::CascadingAbortTransaction();
		}
	});

	CHECK(EmptyInputAttemptCount == 1);
	CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount);
}

TEST_CASE_NAMED(FAutoRTFMStaticMeshFinishCompilationIncludeDependentTests, "AutoRTFM.StaticMesh.FinishCompilation.IncludeDependentMeshes.Dependency", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext]")
{
	FStaticMeshCompilingManager& CompilingManager = FStaticMeshCompilingManager::Get();
	const int32 InitialPendingMeshCount = CompilingManager.GetNumRemainingMeshes();
	TUniquePtr<FQueuedThreadPool> BlockedThreadPool(FQueuedThreadPool::Allocate());
	REQUIRE(BlockedThreadPool->Create(0, 0, TPri_Normal, TEXT("AutoRTFMStaticMeshTest")));
	UStaticMesh* RootMesh = NewObject<UStaticMesh>(GetTransientPackage());
	UStaticMesh* DependentMesh = NewObject<UStaticMesh>(GetTransientPackage());
	// Validate the dependency cache before a task can be queued on the fixture pool.
	AddNaniteAssemblyDependency(DependentMesh, RootMesh);
	DependentMesh->AsyncTask = MakeUnique<FStaticMeshAsyncBuildTask>(DependentMesh, TUniquePtr<FStaticMeshBuildContext>());
	DependentMesh->AsyncTask->StartBackgroundTask(BlockedThreadPool.Get(), EQueuedWorkPriority::Normal, EQueuedWorkFlags::None, 1, TEXT("AutoRTFMStaticMeshTest"));
	CompilingManager.AddStaticMeshesWithDependencies({ DependentMesh });
	CHECK(!RootMesh->IsCompiling());
	CHECK(DependentMesh->IsCompiling());
	CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount + 1);

	ON_SCOPE_EXIT
	{
		if (DependentMesh->AsyncTask.IsValid())
		{
			CompilingManager.FinishCompilation({ DependentMesh });
		}
		DependentMesh->ClearCachedNaniteAssemblyReferences();
		CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount);
	};

	FStaticMeshCompilingManager::FFinishCompilationOptions IncludeDependents;
	IncludeDependents.bIncludeDependentMeshes = true;
	int32 IncludeAttemptCount = 0;
	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::Open([&] { ++IncludeAttemptCount; });
		if (IncludeAttemptCount <= 2)
		{
			CompilingManager.FinishCompilation({ RootMesh }, IncludeDependents);
		}
		else
		{
			AutoRTFM::CascadingAbortTransaction();
		}
	});

	CHECK(IncludeAttemptCount == 2);
	CHECK(!DependentMesh->AsyncTask.IsValid());
	CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount);
}

TEST_CASE_NAMED(FAutoRTFMStaticMeshFinishCompilationExcludeDependentTests, "AutoRTFM.StaticMesh.FinishCompilation.ExcludeDependentMeshes", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext]")
{
	FStaticMeshCompilingManager& CompilingManager = FStaticMeshCompilingManager::Get();
	const int32 InitialPendingMeshCount = CompilingManager.GetNumRemainingMeshes();
	TUniquePtr<FQueuedThreadPool> BlockedThreadPool(FQueuedThreadPool::Allocate());
	REQUIRE(BlockedThreadPool->Create(0, 0, TPri_Normal, TEXT("AutoRTFMStaticMeshTest")));
	UStaticMesh* RootMesh = NewObject<UStaticMesh>(GetTransientPackage());
	UStaticMesh* DependentMesh = NewObject<UStaticMesh>(GetTransientPackage());
	// Validate the dependency cache before a task can be queued on the fixture pool.
	AddNaniteAssemblyDependency(DependentMesh, RootMesh);
	DependentMesh->AsyncTask = MakeUnique<FStaticMeshAsyncBuildTask>(DependentMesh, TUniquePtr<FStaticMeshBuildContext>());
	DependentMesh->AsyncTask->StartBackgroundTask(BlockedThreadPool.Get(), EQueuedWorkPriority::Normal, EQueuedWorkFlags::None, 1, TEXT("AutoRTFMStaticMeshTest"));
	CompilingManager.AddStaticMeshesWithDependencies({ DependentMesh });
	CHECK(!RootMesh->IsCompiling());
	CHECK(DependentMesh->IsCompiling());
	CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount + 1);

	ON_SCOPE_EXIT
	{
		if (DependentMesh->AsyncTask.IsValid())
		{
			CompilingManager.FinishCompilation({ DependentMesh });
		}
		DependentMesh->ClearCachedNaniteAssemblyReferences();
		CHECK(CompilingManager.GetNumRemainingMeshes() == InitialPendingMeshCount);
	};

	int32 AttemptCount = 0;
	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::Open([&] { ++AttemptCount; });
		if (AttemptCount == 1)
		{
			CompilingManager.FinishCompilation({ RootMesh });
		}
		else
		{
			// Bound retries so a regression cannot leave the test transaction spinning.
			AutoRTFM::CascadingAbortTransaction();
		}
	});

	CHECK(AttemptCount == 1);
	CHECK(DependentMesh->AsyncTask.IsValid());
	CHECK(DependentMesh->IsCompiling());
}
#endif // WITH_EDITOR

#endif // WITH_DEV_AUTOMATION_TESTS
