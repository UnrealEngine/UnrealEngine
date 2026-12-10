// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "Async/ManualResetEvent.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Serialization/PackageStore.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

// Base fixture to ignore warnings and errors emitted from the loader for the simulated dumping scenario where we will 
// a stuck loader requiring a dump. We don't want this simulated scenario generating errors on the farm.
class FLoadingTests_DumpState_Base : public FLoadingTests_ZenLoaderOnly_Base
{
public:
	using FLoadingTests_ZenLoaderOnly_Base::FLoadingTests_ZenLoaderOnly_Base;

protected:
	virtual bool SuppressLogWarnings() override
	{
		return true;
	}

	virtual bool SuppressLogErrors() override
	{
		return true;
	}
};

/**
 * Used for creating EPackageLoader::Zen packages. Cross-package FEventNode2 arcs only exist for mixed-loader imports 
 * (i.e. FAsyncPackage2::ImportPackagesRecursiveInner only calls DependsOn when the importer and import loader types differ), 
 * and those arcs are the memory the loader dump code can crash on without proper thread safety. The zen packages created here have 
 * no IoStore chunks, so their loads fail asynchronously which will fire their event nodes, frees the dependent 
 * arc arrays and tear down the packages down on the AsyncLoadingThread while the dump is running on the GameThread.
 */
class FMockZenImportPackageStoreBackend final : public IPackageStoreBackend
{
public:
	explicit FMockZenImportPackageStoreBackend(const TArray<FString>& ZenPackageNames)
	{
		for (const FString& PackageName : ZenPackageNames)
		{
			ZenPackageIds.Add(FPackageId::FromName(FName(*PackageName)));
		}
	}

	virtual EPackageLoader GetSupportedLoaders() override { return EPackageLoader::Zen | EPackageLoader::LinkerLoad; }
	virtual void OnMounted(TSharedRef<const FPackageStoreBackendContext> InContext) override { Context = InContext; }
	virtual void BeginRead() override {}
	virtual void EndRead() override {}
	virtual bool GetPackageRedirectInfo(FPackageId PackageId, FName& OutSourcePackageName, FPackageId& OutRedirectedToPackageId) override { return false; }

	virtual EPackageStoreEntryStatus GetPackageStoreEntry(FPackageId PackageId, FName PackageName, FPackageStoreEntry& OutPackageStoreEntry) override
	{
		if (ZenPackageIds.Contains(PackageId))
		{
			OutPackageStoreEntry = FPackageStoreEntry
				{
					.LoaderType = EPackageLoader::Zen
				};

			// Held Pending until the test flips availability: the importers' dependency arcs
			// are added regardless of the pending state, so this pins the packages alive until
			// every importer has attached. Whether the multi-dependent arc arrays even get
			// built is otherwise an IO-latency race between importer setup and package failure,
			// so we explicitly control that here to ensure determinism of the test.
			return bZenPackagesAvailable.load() ? EPackageStoreEntryStatus::Ok : EPackageStoreEntryStatus::Pending;
		}

		// Fall through to the real backends for every other package.
		return EPackageStoreEntryStatus::Missing;
	}

	void SetZenPackagesAvailable(bool bAvailable)
	{
		bZenPackagesAvailable.store(bAvailable);
		if (bAvailable && Context)
		{
			// Wake the loader so it re-resolves the pending zen pacakges, whose chunkless IO will then fail
			Context->PendingEntriesAdded.Broadcast();
		}
	}

private:
	TSet<FPackageId> ZenPackageIds;
	TSharedPtr<const FPackageStoreBackendContext> Context;
	std::atomic<bool> bZenPackagesAvailable{ false };
};

/**
 * Package graph for stalling the loader while an independent subgraph churns.
 *
 * - The 'blocker' package reports not-ready-for-postload until the test releases it. This simulates a stall
 *   which the stalldetector would then call Dump on.
 * - The 'free' packages carry real saved references to zen packages, with several
 *   importers per package. At load time the mock package store declares the packages as zen,
 *   so each importer adds a mixed-loader dependency arc to its package's ExportsSerialized
 *   node that builds the multi-dependent arc arrays the dump will walk. 
 * - The zen packages then fail their IO, completing their loading work (which frees any arc arrays) and tearing the failed
 *   packages down (possibly on the ALT if enabled)
 */
class FDumpStateStallScope
{
public:
	static constexpr int32 FreePackageCount = 8;
	static constexpr int32 ZenPackageCount = 2;
	static constexpr int32 ImportersPerZenPackage = FreePackageCount / ZenPackageCount;
	static constexpr const TCHAR* BlockerPackagePath = TEXT("/Engine/LoadingTests_DumpState_Blocker");
	static constexpr const TCHAR* RootPackagePath = TEXT("/Engine/LoadingTests_DumpState_Root");
	static constexpr const TCHAR* FreePackagePrefix = TEXT("/Engine/LoadingTests_DumpState_Free");
	static constexpr const TCHAR* ZenPackagePackagePrefix = TEXT("/Engine/LoadingTests_DumpState_ZenPackage");

	UE::FManualResetEvent BlockerEntered;
	UE::FManualResetEvent BlockerRelease;

	TArray<FString> FreePackageNames;
	TArray<FString> ZenPackagePackageNames;
	TArray<FString> AllPackageNames;

	explicit FDumpStateStallScope(FAutomationTestBase* InAutomationTest)
		: AutomationTest(*InAutomationTest)
	{
		// Make sure the async loading queue is empty before beginning.
		FlushAsyncLoading();

		CreateAndSavePackages();

		// Unload everything so the test cycles do real loading work.
		GarbageCollectLoaded();

		// From here on, loads of the zen packages resolve through the mock store as zen
		// packages without backing data instead of their loose files.
		MockBackend = MakeShared<FMockZenImportPackageStoreBackend>(ZenPackagePackageNames);
		FPackageStore::Get().Mount(MockBackend.ToSharedRef(), MAX_int32 /*Priority*/);

		// Park the blocker in front of its postload.
		UAsyncLoadingTests_Shared::OnIsReadyForAsyncPostLoad.BindLambda(
			[this](const UAsyncLoadingTests_Shared* Object)
			{
				if (Object->GetPackage()->GetName() == BlockerPackagePath)
				{
					BlockerEntered.Notify();
					return BlockerRelease.IsNotified();
				}
				return true;
			});
	}

	~FDumpStateStallScope()
	{
		// Unclog the loader and cleanup
		BlockerRelease.Notify();
		MockBackend->SetZenPackagesAvailable(true);
		FlushAsyncLoading();

		UAsyncLoadingTests_Shared::OnIsReadyForAsyncPostLoad.Unbind();

		GarbageCollectLoaded();

		for (const FString& PackageName : AllPackageNames)
		{
			IFileManager::Get().Delete(*FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()));
		}
	}

	void ResetForCycle()
	{
		BlockerEntered.Reset();
		BlockerRelease.Reset();
		MockBackend->SetZenPackagesAvailable(false);
	}

	void ReleaseZenPackages()
	{
		MockBackend->SetZenPackagesAvailable(true);
	}

	/**
	 * Unloads whatever test packages made it into memory. Unlike FLoadingTestsScope's helper
	 * this cannot assert on presence: the free packages fail to load by design (their zen
	 * imports have no data), so most cycles leave only the root and blocker behind.
	 */
	void GarbageCollectLoaded()
	{
		for (const FString& PackageName : AllPackageNames)
		{
			if (UPackage* Package = FindObject<UPackage>(nullptr, *PackageName))
			{
				ForEachObjectWithPackage(Package,
					[](UObject* Object)
					{
						Object->ClearFlags(RF_Standalone);
						return true;
					}
				);
			}
		}

		// Make sure the GIsInitialLoad flag is false. Otherwise GC does nothing.
		TGuardValue<bool> GuardIsInitialLoad(GIsInitialLoad, false);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

private:
	FAutomationTestBase& AutomationTest;
	TSharedPtr<FMockZenImportPackageStoreBackend> MockBackend;

	void CreateAndSavePackages()
	{
		auto CreateTestObject = [](const FString& PackageName)
			{
				UPackage* Package = CreatePackage(*PackageName);
				return NewObject<UAsyncLoadingTests_Shared>(Package, FLoadingTestsScope::ObjectName, RF_Public | RF_Standalone);
			};

		// The packages must exist as real objects when the free packages are saved so the
		// references land in the free packages' linker import tables; the loader builds a
		// LinkerLoad package's import list from its import table, not from the store entry.
		TArray<UAsyncLoadingTests_Shared*> ZenPackageObjects;
		for (int32 Index = 0; Index < ZenPackageCount; ++Index)
		{
			const FString PackageName = FString::Printf(TEXT("%s%d"), ZenPackagePackagePrefix, Index);
			ZenPackagePackageNames.Add(PackageName);
			AllPackageNames.Add(PackageName);
			ZenPackageObjects.Add(CreateTestObject(PackageName));
		}

		UAsyncLoadingTests_Shared* BlockerObject = CreateTestObject(BlockerPackagePath);
		AllPackageNames.Add(BlockerPackagePath);

		for (int32 Index = 0; Index < FreePackageCount; ++Index)
		{
			const FString PackageName = FString::Printf(TEXT("%s%d"), FreePackagePrefix, Index);
			FreePackageNames.Add(PackageName);
			AllPackageNames.Add(PackageName);

			UAsyncLoadingTests_Shared* FreeObject = CreateTestObject(PackageName);
			FreeObject->HardReference = ZenPackageObjects[Index / ImportersPerZenPackage];

			// Each importer also imports the gated blocker so it cannot conclude after its zen
			// import fails: it stays in flight holding its ImportedAsyncPackages reference,
			// which pins the failed package alive and reachable through the dump's import recursion for the whole
			// stalled window. This mirrors stalls where importers waiting on a stalled subgraph 
			// keep referencing mixed imports whose nodes already fired.
			FreeObject->HardReference2 = BlockerObject;
		}

		UAsyncLoadingTests_Shared* RootObject = CreateTestObject(RootPackagePath);
		RootObject->HardReference = BlockerObject;
		AllPackageNames.Add(RootPackagePath);

		for (const FString& PackageName : AllPackageNames)
		{
			UPackage* Package = FindObject<UPackage>(nullptr, *PackageName);
			// To avoid an error on save, we need to mark the package as fully loaded.
			Package->MarkAsFullyLoaded();
			check(UPackage::SavePackage(Package, nullptr, *FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()), FSavePackageArgs()));
		}
	}
};

/**
 * Regression test confirming we can safely dump loader state while the ALT (or worker threads) may still 
 * be working on packages event nodes. We've had issues in the past with FAsyncPackage2 being freed during dumps 
 * and FEventNode2 dependencies being released (dependents 'arcs', see "FreeArcs" in AsyncLoading2.cpp) 
 * while dumping package load state. 
 *
 * This test setup is complex in order to ensure deterministic testing of thread safety across multiple loading threads. 
 * It is recommended to read the comments outlining the setup above FDumpStateStallScope as it explains why this test 
 * requires mixing of linkerload and zen packages. While the ALT is required for validating thread safety, we run the 
 * test when the ALT is disabled to at least validate we don't crash under simpler singlethreaded scenarios.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_DumpState_StalledWithConcurrentCompletions,
	FLoadingTests_DumpState_Base,
	TEXT("System.Engine.Loading.DumpState.StalledWithConcurrentCompletions"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_DumpState_StalledWithConcurrentCompletions::RunTest(const FString& Parameters)
{
	IConsoleObject* ConsoleObject = IConsoleManager::Get().FindConsoleObject(TEXT("s.LoaderDumpState"));
	IConsoleCommand* DumpCommand = ConsoleObject ? ConsoleObject->AsCommand() : nullptr;
	if (!DumpCommand)
	{
		AddInfo(TEXT("s.LoaderDumpState not found (ALT2_DUMP_STATE_ON_HANG disabled in this build); skipping"));
		return true;
	}

	if (!IsAsyncLoadingMultithreaded())
	{
		AddInfo(TEXT("Async loading thread is disabled; nothing runs concurrently with the dump so coverage is reduced"));
	}

	auto Dump = [DumpCommand]()
		{
			DumpCommand->Execute(TArray<FString>(), nullptr, *GLog);
		};

	std::atomic<int32> FreeCompletedCount{ 0 };
	FDumpStateStallScope Scope(this);

	constexpr int32 NumCycles = 2;
	constexpr int32 PostReleaseDumpCount = 16;
	for (int32 Cycle = 0; Cycle < NumCycles; ++Cycle)
	{
		Scope.ResetForCycle();

		FreeCompletedCount.store(0);
		FLoadPackageAsyncDelegate FreeCompletedFn = FLoadPackageAsyncDelegate::CreateLambda(
			[&FreeCompletedCount] AUTORTFM_OPEN (const FName&, UPackage*, EAsyncLoadingResult::Type)
			{
				++FreeCompletedCount;
			});

		LoadPackageAsync(FDumpStateStallScope::RootPackagePath);
		LoadPackageAsync(FDumpStateStallScope::BlockerPackagePath);
		for (const FString& PackageName : Scope.FreePackageNames)
		{
			LoadPackageAsync(PackageName, FreeCompletedFn);
		}

		// Let the graph settle into the stall. 
		// The blocker package waits at the start of its postload and every importer attaches its dependency arc to zen/cooked packages.
		const double SettleEndTime = FPlatformTime::Seconds() + 0.3;
		while (FPlatformTime::Seconds() < SettleEndTime)
		{
			ProcessAsyncLoadingUntilComplete([]() { return false; }, 0.01);
			FPlatformProcess::SleepNoStats(0.005f);
		}
		TestTrue(TEXT("The blocker package should be holding the loader stalled"), Scope.BlockerEntered.IsNotified() 
			|| !IsAsyncLoadingMultithreaded() // Cannot guarantee we are stalled if we aren't using the ALT
		);

		// Dump the stuck graph once, mirroring what the stall detector does.
		Dump();

		// Release the zen packages: their chunkless IO fails on the loader threads, firing the ExportsSerialized nodes 
		// and freeing the fully-populated arc arrays while these dumps keep walking the graph. The load failures are all 
		// processed on the ALT and the gated blocker package keeps the importers pinned and dumpable for the whole window.
		Scope.ReleaseZenPackages();
		for (int32 DumpIndex = 0; DumpIndex < PostReleaseDumpCount; ++DumpIndex)
		{
			FPlatformProcess::SleepNoStats(0.005f);
			Dump();
		}

		// Let the stalled subgraph finish
		Scope.BlockerRelease.Notify();
		FlushAsyncLoading();

		TestEqual(TEXT("All free package requests should have completed"), FreeCompletedCount.load(), FDumpStateStallScope::FreePackageCount);
		TestTrue(TEXT("Root object should be loaded after flush"), 
			FindObject<UAsyncLoadingTests_Shared>(nullptr, *(FString(FDumpStateStallScope::RootPackagePath) + TEXT(".") + FLoadingTestsScope::ObjectName)) != nullptr);

		// Unload everything so the next cycle does real loading work again.
		Scope.GarbageCollectLoaded();
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
