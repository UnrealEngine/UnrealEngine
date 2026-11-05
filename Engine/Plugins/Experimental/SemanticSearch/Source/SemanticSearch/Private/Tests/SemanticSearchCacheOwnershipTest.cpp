// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/IConsoleManager.h"
#include "HybridSearchIndex.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SearchCacheCollection.h"
#include "SemanticSearchIndexing.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"

#include <atomic>

namespace UE::SemanticSearch::Private
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSemanticSearchCacheOwnershipTest,
	"System.SemanticSearch.Indexing.CacheOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSemanticSearchCacheOwnershipTest::RunTest(const FString& Parameters)
{
	FSemanticSearchModule Module;
	Module.BaseCache = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Module.BaseCache->AddRoots({TEXT("/Engine"), TEXT("/Game"), TEXT("/Shared")});

	TestTrue(TEXT("Engine assets have a cache destination"), Module.CanIndexAsset(TEXT("/Engine/Asset"), {}));
	TestTrue(TEXT("Game assets have a cache destination"), Module.CanIndexAsset(TEXT("/Game/Asset"), {}));
	TestTrue(TEXT("Base plugin assets have a cache destination"), Module.CanIndexAsset(TEXT("/Shared/Asset"), {}));
	TestFalse(TEXT("Base ownership requires a root boundary"), Module.CanIndexAsset(TEXT("/SharedExtra/Asset"), {}));
	TestFalse(TEXT("Unknown roots cannot start preprocessing"), Module.CanIndexAsset(TEXT("/Unowned/Asset"), {}));
	TestFalse(TEXT("Project assets wait until their root is registered"), Module.CanIndexAsset(TEXT("/Island/Asset"), {}));

	FSearchCacheSessionPtr Project = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Project->AddRoots({TEXT("/Island")});
	const TArray<FSearchCacheSessionPtr> Sessions = {Project};
	TestTrue(TEXT("A registered project can index before its asynchronous mount completes"),
		Module.CanIndexAsset(TEXT("/Island/Asset"), Sessions));
	TestFalse(TEXT("Project ownership requires a root boundary"), Module.CanIndexAsset(TEXT("/IslandExtra/Asset"), Sessions));
	Project->AddRoots({TEXT("/AddedPlugin")});
	TestTrue(TEXT("A registered root refresh is eligible"), Module.CanIndexAsset(TEXT("/AddedPlugin/Asset"), Sessions));

	Project->bMountFailed.store(true, std::memory_order_release);
	TestFalse(TEXT("A failed mount cannot start preprocessing"), Module.CanIndexAsset(TEXT("/Island/Asset"), Sessions));
	Project->bMountFailed.store(false, std::memory_order_release);
	TestTrue(TEXT("A mount retry makes the registered root eligible"), Module.CanIndexAsset(TEXT("/Island/Asset"), Sessions));
	Project->bActive.store(false, std::memory_order_release);
	TestFalse(TEXT("A captured closed session cannot start preprocessing"), Module.CanIndexAsset(TEXT("/Island/Asset"), Sessions));

	TArray<FSearchCacheSessionPtr> PreparedSessions = Module.CaptureProjectSessions();
	Project->bActive.store(true, std::memory_order_release);
	Module.ProjectCaches.Add(Project);
	TArray<FAssetData> PreparedAssets;
	PreparedAssets.AddDefaulted_GetRef().PackageName = FName("/Island/Asset");
	PreparedAssets.AddDefaulted_GetRef().PackageName = FName("/Unowned/Asset");
	Module.FilterIndexableAssets(PreparedAssets, PreparedSessions);
	TestEqual(TEXT("A project registered during preparation remains in the batch"), PreparedAssets.Num(), 1);
	TestTrue(TEXT("The newly registered session is retained for batch callbacks"), PreparedSessions.Contains(Project));
	Module.FilterIndexableAssets(PreparedAssets, PreparedSessions);
	TestEqual(TEXT("Refreshing destinations does not duplicate captured sessions"), PreparedSessions.Num(), 1);

	Project->bActive.store(false, std::memory_order_release);
	const FSearchCacheSessionPtr ReopenedProject = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	ReopenedProject->AddRoots({TEXT("/Island"), TEXT("/ReopenedOnly")});
	Module.ProjectCaches = {ReopenedProject};
	PreparedAssets.Reset();
	PreparedAssets.AddDefaulted_GetRef().PackageName = FName("/Island/Asset");
	PreparedAssets.AddDefaulted_GetRef().PackageName = FName("/ReopenedOnly/Asset");
	Module.FilterIndexableAssets(PreparedAssets, PreparedSessions);
	TestEqual(TEXT("Prepared assets from a closed session cannot migrate to its replacement"), PreparedAssets.Num(), 1);
	TestTrue(TEXT("Newly registered roots without a captured owner remain eligible"),
		PreparedAssets.ContainsByPredicate([](const FAssetData& Asset) { return Asset.PackageName == FName("/ReopenedOnly/Asset"); }));
	TestTrue(TEXT("Captured session identity survives the refresh"), PreparedSessions.Contains(Project));
	TestTrue(TEXT("The replacement session is available for its new roots"), PreparedSessions.Contains(ReopenedProject));

	TArray<FAssetData> Batch;
	Batch.AddDefaulted_GetRef().PackageName = FName("/Unowned/Asset");
	Module.IndexAssetsBatch(MoveTemp(Batch), true, {});
	TestTrue(TEXT("Unsupported assets are removed before batch submission"), Batch.IsEmpty());
	TestTrue(TEXT("An unsupported batch schedules no preprocessing"), Module.IndexingPreparationTasks.IsEmpty());
	TestEqual(TEXT("An unsupported batch does not start indexing progress"), Module.IndexingTotal, 0);

	Module.BaseCache.Reset();
	TestTrue(TEXT("Single-file caches continue accepting arbitrary roots"), Module.CanIndexAsset(TEXT("/Unowned/Asset"), {}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSemanticSearchEmptyBatchHttpTest,
	"System.SemanticSearch.Indexing.EmptyBatchHttp", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSemanticSearchEmptyBatchHttpTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* Enabled = IConsoleManager::Get().FindConsoleVariable(TEXT("SemanticSearch.Enabled"));
	IConsoleVariable* MaxHostConnections = IConsoleManager::Get().FindConsoleVariable(TEXT("HTTP.Curl.MaxHostConnections"));
	IConsoleVariable* MaxConcurrentRequests = IConsoleManager::Get().FindConsoleVariable(TEXT("http.MaxConcurrentRequests"));
	if (!TestNotNull(TEXT("The feature toggle is registered"), Enabled)
		|| !TestNotNull(TEXT("The HTTP host limit is registered"), MaxHostConnections)
		|| !TestNotNull(TEXT("The HTTP request limit is registered"), MaxConcurrentRequests)
		|| !TestFalse(TEXT("Indexing is idle before changing global HTTP settings"), FSemanticSearchModule::Get().IsIndexingInProgress()))
	{
		return false;
	}

	FSemanticSearchModule Module;
	Module.BaseCache = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Module.BaseCache->AddRoots({TEXT("/Game")});
	const int32 OriginalEnabled = Enabled->GetInt();
	const EConsoleVariableFlags EnabledFlags = Enabled->GetFlags();
	const int32 OriginalMaxHostConnections = MaxHostConnections->GetInt();
	const EConsoleVariableFlags MaxHostConnectionsFlags = MaxHostConnections->GetFlags();
	const int32 OriginalMaxConcurrentRequests = MaxConcurrentRequests->GetInt();
	const EConsoleVariableFlags MaxConcurrentRequestsFlags = MaxConcurrentRequests->GetFlags();
	ON_SCOPE_EXIT
	{
		FTaskGraphInterface::Get().WaitUntilTasksComplete(Module.IndexingPreparationTasks, ENamedThreads::GameThread);
		Module.ResetProgressState();
		MaxHostConnections->Set(OriginalMaxHostConnections, ECVF_SetByConsole);
		MaxHostConnections->SetFlags(MaxHostConnectionsFlags);
		MaxConcurrentRequests->Set(OriginalMaxConcurrentRequests, ECVF_SetByConsole);
		MaxConcurrentRequests->SetFlags(MaxConcurrentRequestsFlags);
		Enabled->Set(OriginalEnabled, ECVF_SetByConsole);
		Enabled->SetFlags(EnabledFlags);
	};
	Enabled->Set(1, ECVF_SetByConsole);
	MaxHostConnections->SetFlags(static_cast<EConsoleVariableFlags>(MaxHostConnectionsFlags & ~ECVF_SetByMask));
	MaxConcurrentRequests->SetFlags(static_cast<EConsoleVariableFlags>(MaxConcurrentRequestsFlags & ~ECVF_SetByMask));
	MaxHostConnections->Set(4, ECVF_SetByCode);
	MaxConcurrentRequests->Set(17, ECVF_SetByCode);

	const auto SubmitUnownedBatch = [&Module]()
	{
		Module.IndexingRequest = MakeShared<FIndexingRequest, ESPMode::ThreadSafe>();
		Module.IndexingRequest->IndexId = FHybridSearchIndex::Get().GetIndexId();
		Module.IndexingRequest->CompleteQueries();
		Module.IndexingRequest->Assets.AddDefaulted_GetRef().PackageName = FName("/Unowned/Asset");
		Module.SubmitPreparedIndexing();
	};
	SubmitUnownedBatch();
	TestEqual(TEXT("An entirely filtered batch preserves the HTTP host limit"), MaxHostConnections->GetInt(), 4);
	TestEqual(TEXT("An entirely filtered batch preserves the HTTP request limit"), MaxConcurrentRequests->GetInt(), 17);
	TestFalse(TEXT("An entirely filtered batch starts no indexing"), Module.bIndexingInProgress.load(std::memory_order_acquire));

	Module.bIndexingInProgress.store(true, std::memory_order_release);
	Module.IndexingTotal = 1;
	MaxHostConnections->Set(0, ECVF_SetByCode);
	MaxConcurrentRequests->Set(9999, ECVF_SetByCode);
	SubmitUnownedBatch();
	TestEqual(TEXT("An empty batch preserves another batch's HTTP host override"), MaxHostConnections->GetInt(), 0);
	TestEqual(TEXT("An empty batch preserves another batch's HTTP request override"), MaxConcurrentRequests->GetInt(), 9999);
	TestTrue(TEXT("An empty batch leaves existing indexing active"), Module.bIndexingInProgress.load(std::memory_order_acquire));
	return true;
}

}

#endif
