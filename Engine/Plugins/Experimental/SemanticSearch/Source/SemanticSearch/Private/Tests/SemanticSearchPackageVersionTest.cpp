// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryState.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetSearchCache.h"
#include "Async/Async.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HybridSearchIndex.h"
#include "IContentBrowserSingleton.h"
#include "Misc/NamePermissionList.h"
#include "ISemanticSearchModule.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Settings/SemanticSearchSettings.h"
#include "TextIndex/BM25Index.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "VectorIndex/FlatVectorIndex.h"
#include "VectorIndex/PQVectorIndex.h"

#include <atomic>

namespace UE::SemanticSearch
{
struct FQueuedPackageVersionTestState
{
	FAssetData Asset;
	FString Path;
	int64 EmptyCacheBytes = 0;
	FIoHash CurrentHash;
	TArray<uint8> CurrentVector;
	TArray<uint8> CurrentText;
	TArray<uint8> OldCodes;
	bool bQuantized = false;
	bool bBatchReplacements = false;
	bool bPermissions = false;
	bool bTraining = false;
	TSharedPtr<FPathPermissionList> PrivatePermissions;
	int32 ResultCount = INDEX_NONE;
	TArray<FAssetData> BatchAssets;
	int32 PendingSearches = 0;
	int32 Phase = 0;
	int32 OriginalEnabled = 0;
	EConsoleVariableFlags OriginalFlags = ECVF_Default;
	bool bOriginalAutoIndex = false;
	bool bOriginalHybrid = false;
	std::atomic<bool> bWorkerBlocked{false};
	std::atomic<bool> bReleaseWorker{false};
	std::atomic<bool> bWorkerTimedOut{false};
	double StartTime = FPlatformTime::Seconds();

	void SetPackageHash(const FIoHash& Hash) const
	{
		FAssetRegistryState RegistryState;
		RegistryState.CreateOrGetAssetPackageData(Asset.PackageName)->SetPackageSavedHash(Hash);
		IAssetRegistry::GetChecked().AppendState(RegistryState);
	}

	~FQueuedPackageVersionTestState()
	{
		bReleaseWorker = true;
		if (PrivatePermissions)
		{
			PrivatePermissions->UnregisterOwner(FName("QueuedPackageVersionTest"));
		}
		FHybridSearchIndex::Get().Unload();
		// Loading another cache waits for the retired save before fixture cleanup.
		FHybridSearchIndex::Get().LoadFromFile(FString());
		IAssetRegistry::GetChecked().PackageDeleted(CreatePackage(*Asset.PackageName.ToString()));
		IConsoleVariable* Enabled = IConsoleManager::Get().FindConsoleVariable(TEXT("SemanticSearch.Enabled"));
		Enabled->Set(0, ECVF_SetByConsole);
		IConsoleManager::Get().CallAllConsoleVariableSinks();
		USemanticSearchSettings* Settings = GetMutableDefault<USemanticSearchSettings>();
		Settings->bAutoIndexCachedOnStartup = bOriginalAutoIndex;
		Settings->bEnableHybridSearch = bOriginalHybrid;
		Enabled->Set(OriginalEnabled, ECVF_SetByConsole);
		Enabled->SetFlags(OriginalFlags);
		IConsoleManager::Get().CallAllConsoleVariableSinks();
		IFileManager::Get().Delete(*Path);
	}
};

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FSemanticSearchQueuedPackageVersionTest,
	"System.SemanticSearch.Index.QueuedPackageVersions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FSemanticSearchQueuedPackageVersionTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
#if SEMANTICSEARCH_USE_SHIPPED_CODEBOOK
	// Only the cooked editors sets this, and its visibility rules can hide the /Game fixture asset. The index keeps
	// only visible assets resident, so the fixture vectors never load and every variant times out.
	return;
#else
	OutNames = {TEXT("Flat"), TEXT("PQ"), TEXT("FlatBatchReplacements"), TEXT("PQBatchReplacements"),
		TEXT("FlatPermissions"), TEXT("PQPermissions"), TEXT("FlatTraining"), TEXT("PQTraining")};
	OutCommands = OutNames;
#endif
}

bool FSemanticSearchQueuedPackageVersionTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FQueuedPackageVersionTestState> State = MakeShareable(new FQueuedPackageVersionTestState(),
		[](FQueuedPackageVersionTestState* Released)
		{
			if (IsInGameThread())
			{
				delete Released;
			}
			else
			{
				AsyncTask(ENamedThreads::GameThread, [Released]() { delete Released; });
			}
		});
	IConsoleVariable* Enabled = IConsoleManager::Get().FindConsoleVariable(TEXT("SemanticSearch.Enabled"));
	State->OriginalEnabled = Enabled->GetInt();
	State->OriginalFlags = Enabled->GetFlags();
	USemanticSearchSettings* Settings = GetMutableDefault<USemanticSearchSettings>();
	State->bOriginalAutoIndex = Settings->bAutoIndexCachedOnStartup;
	State->bOriginalHybrid = Settings->bEnableHybridSearch;
	Settings->bAutoIndexCachedOnStartup = false;
	Settings->bEnableHybridSearch = true;
	Enabled->Set(1, ECVF_SetByConsole);
	IConsoleManager::Get().CallAllConsoleVariableSinks();
	ISemanticSearchModule::Get().Initialize();
	State->Asset.PackagePath = FName("/Game/SemanticSearchTests");
	State->Asset.PackageName = FName(*(State->Asset.PackagePath.ToString() / FGuid::NewGuid().ToString()));
	State->Asset.AssetName = FName("VersionedAsset");
	State->Asset.AssetClassPath = UAssetImportData::StaticClass()->GetClassPathName();
	FAssetRegistryState RegistryState;
	RegistryState.AddAssetData(new FAssetData(State->Asset));
	IAssetRegistry::GetChecked().AppendState(RegistryState);
	State->CurrentHash = FIoHash::HashBuffer("current", 7);
	State->SetPackageHash(State->CurrentHash);
	const TOptional<FAssetPackageData> Package = IAssetRegistry::GetChecked().GetAssetPackageDataCopy(State->Asset.PackageName);
	if (!TestTrue(TEXT("Fixture package version is registered"), Package && Package->GetPackageSavedHash() == State->CurrentHash))
	{
		return false;
	}
	State->Path = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / (FGuid::NewGuid().ToString() + TEXT(".cache"));
	State->bQuantized = Parameters.StartsWith(TEXT("PQ"));
	State->bBatchReplacements = Parameters.EndsWith(TEXT("BatchReplacements"));
	State->bPermissions = Parameters.EndsWith(TEXT("Permissions"));
	State->bTraining = Parameters.EndsWith(TEXT("Training"));
	if (State->bPermissions)
	{
		State->PrivatePermissions = IContentBrowserSingleton::Get().GetShowPrivateContentPermissionList();
		State->PrivatePermissions->AddDenyListItem(FName("QueuedPackageVersionTest"), State->Asset.PackageName);
	}
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 2 * sizeof(float);
	TSharedPtr<IVectorIndex> VectorIndex;
	const TArray<float> CurrentVector = {1.0f, 0.0f};
	if (State->bQuantized)
	{
		TSharedRef<FPQVectorIndex> Quantized = MakeShared<FPQVectorIndex>(2, 1, 8);
		TArray<float> Training;
		for (int32 Row = 0; Row < 10240; ++Row)
		{
			Training.Add(float(Row % 256) / 255.0f);
			Training.Add(float((Row * 53) % 256) / 255.0f);
		}
		Quantized->Train(Training, 10240);
		Policy.IndexType = uint8(ESemanticSearchIndexType::PQ);
		Policy.VectorBytes = Quantized->GetCodeSize();
		Policy.Codebook = Quantized->SerializeCodebook();
		Policy.CodebookHash = Quantized->GetCodebookHash();
		State->CurrentVector = Quantized->Quantize(CurrentVector, 1);
		State->OldCodes = Quantized->Quantize(TArray<float>{0.0f, 1.0f}, 1);
		VectorIndex = Quantized;
	}
	else
	{
		VectorIndex = MakeShared<FFlatVectorIndex>(2);
		State->CurrentVector.Append(reinterpret_cast<const uint8*>(CurrentVector.GetData()), 2 * sizeof(float));
	}
	FHybridSearchIndex& Index = FHybridSearchIndex::Get();
	if (!Index.Unload())
	{
		AddError(TEXT("Could not unload the previous index."));
		return false;
	}
	{
		FAssetSearchCache Cache;
		Cache.Create(State->Path, Policy);
		if (!TestTrue(TEXT("Save empty version fixture"), Cache.Save(State->Path)))
		{
			return false;
		}
	}
	State->EmptyCacheBytes = IFileManager::Get().FileSize(*State->Path);
	if (!TestTrue(TEXT("Open version fixture"), Index.LoadFromFile(State->Path, VectorIndex.Get())))
	{
		return false;
	}
	if (State->bBatchReplacements)
	{
		FAssetRegistryState BatchRegistry;
		for (int32 AssetIndex = 0; AssetIndex < 32; ++AssetIndex)
		{
			FAssetData Asset = State->Asset;
			Asset.AssetName = FName(*FString::Printf(TEXT("BatchAsset%d"), AssetIndex));
			BatchRegistry.AddAssetData(new FAssetData(Asset));
			State->BatchAssets.Add(MoveTemp(Asset));
		}
		IAssetRegistry::GetChecked().AppendState(BatchRegistry);
	}
	Index.StartCommandQueue();
	Index.SetAssetVisibilityFilter(ISemanticSearchModule::GetAssetVisibilityFilter());
	for (const FAssetData& Asset : State->BatchAssets)
	{
		if (State->bQuantized)
		{
			Index.AddQuantized(Asset, State->CurrentVector, TEXT("obsolete"), {}, Index.GetIndexId());
		}
		else
		{
			Index.Add(Asset, CurrentVector, TEXT("obsolete"), {}, Index.GetIndexId());
		}
	}
	State->CurrentText = FBM25Index::BuildDocument(State->Asset.GetObjectPathString(), TEXT("current current document"), {});
	if (State->bQuantized)
	{
		Index.AddQuantized(State->Asset, State->CurrentVector, TEXT("current current document"), {}, Index.GetIndexId());
	}
	else
	{
		Index.Add(State->Asset, CurrentVector, TEXT("current current document"), {}, Index.GetIndexId());
	}
	auto Update = [this, State]()
	{
		FHybridSearchIndex& Index = FHybridSearchIndex::Get();
		if (FPlatformTime::Seconds() - State->StartTime > 30.0)
		{
			State->bReleaseWorker = true;
			AddError(TEXT("Queued package-version test timed out."));
			return true;
		}
		if (State->Phase == 5 || State->Phase == 6)
		{
			if (State->ResultCount == INDEX_NONE)
			{
				return false;
			}
			if (State->Phase == 6)
			{
				TestEqual(TEXT("Stale cached embeddings are excluded from training"), State->ResultCount, 0);
				return true;
			}
			TestEqual(TEXT("Current cached embedding is available for training"), State->ResultCount, 1);
			State->SetPackageHash(FIoHash::HashBuffer("newer", 5));
			State->ResultCount = INDEX_NONE;
			State->Phase = 6;
			Index.ExtractEmbeddingsAsync({GetAssetIndexID(State->Asset)}, [State](TArray<int64>&& IDs, TArray<float>&&, int32)
			{
				State->ResultCount = IDs.Num();
			});
			return false;
		}
		if (State->Phase == 8)
		{
			if (Index.GetCachedIndexStats().VectorCount != 0 || Index.GetCachedIndexStats().BM25Count != 0)
			{
				return false;
			}
			if (State->bQuantized)
			{
				Index.AddQuantized(State->Asset, State->CurrentVector, TEXT("late result"), {}, Index.GetIndexId());
			}
			else
			{
				Index.Add(State->Asset, {1.0f, 0.0f}, TEXT("late result"), {}, Index.GetIndexId());
			}
			FAssetData Marker = State->Asset;
			Marker.AssetName = FName("CompletionMarker");
			Index.MarkFailed(Marker, EAssetIndexFailureReason::Provider, Index.GetIndexId());
			State->bReleaseWorker = true;
			State->Phase = 2;
			return false;
		}
		if (State->Phase == 9)
		{
			if (State->ResultCount == INDEX_NONE)
			{
				return false;
			}
			TestEqual(TEXT("Permission expansion reloads the late cached result"), State->ResultCount, 1);
			return true;
		}
		if (State->Phase == 7)
		{
			if (State->ResultCount == INDEX_NONE)
			{
				return false;
			}
			TestEqual(TEXT("Late results cannot restore restricted search membership"), State->ResultCount, 0);
			TestEqual(TEXT("Restricted vectors stay nonresident"), Index.GetCachedIndexStats().VectorCount, 0);
			TestEqual(TEXT("Restricted text stays nonresident"), Index.GetCachedIndexStats().BM25Count, 0);
			FAssetRegistryState RegistryState;
			RegistryState.AddAssetData(new FAssetData(State->Asset));
			IAssetRegistry::GetChecked().AppendState(RegistryState);
			Index.UpdateAssetMetadata({State->Asset});
			State->ResultCount = INDEX_NONE;
			State->Phase = 9;
			Index.SearchAsync(TEXT("late result"), {1.0f, 0.0f}, 1, {}, TNumericLimits<float>::Max(),
				[State](TArray<FHybridSearchResult>&& Results) { State->ResultCount = Results.Num(); });
			return false;
		}
		if (State->Phase == 0)
		{
			if (Index.GetCachedIndexStats().VectorCount != 1 + State->BatchAssets.Num())
			{
				return false;
			}
			if (State->bTraining)
			{
				State->Phase = 5;
				Index.ExtractEmbeddingsAsync({GetAssetIndexID(State->Asset)}, [State](TArray<int64>&& IDs, TArray<float>&&, int32)
				{
					State->ResultCount = IDs.Num();
				});
				return false;
			}
			State->Phase = 1;
			Index.QuantizeAsync({1.0f, 0.0f}, [State](TArray<uint8>&&, bool)
			{
				State->bWorkerBlocked = true;
				const double Deadline = FPlatformTime::Seconds() + 5.0;
				while (!State->bReleaseWorker && FPlatformTime::Seconds() < Deadline)
				{
					FPlatformProcess::SleepNoStats(0.001f);
				}
				State->bWorkerTimedOut = !State->bReleaseWorker;
			});
			return false;
		}
		if (State->Phase == 1)
		{
			if (!State->bWorkerBlocked)
			{
				return false;
			}
			if (State->bPermissions)
			{
				FAssetData Restricted = State->Asset;
				Restricted.PackageFlags |= PKG_NotExternallyReferenceable;
				FAssetRegistryState RegistryState;
				RegistryState.AddAssetData(new FAssetData(Restricted));
				IAssetRegistry::GetChecked().AppendState(RegistryState);
				Index.UpdateAssetMetadata({Restricted});
				State->bReleaseWorker = true;
				State->Phase = 8;
				return false;
			}
			if (State->bBatchReplacements)
			{
				for (const FAssetData& Asset : State->BatchAssets)
				{
					if (State->bQuantized)
					{
						Index.AddQuantized(Asset, State->CurrentVector, TEXT("replacement replacement"), {}, Index.GetIndexId());
					}
					else
					{
						Index.Add(Asset, {1.0f, 0.0f}, TEXT("replacement replacement"), {}, Index.GetIndexId());
					}
				}
				Index.Add(State->BatchAssets[0], {1.0f, 0.0f}, TEXT("finalword"), {}, Index.GetIndexId());
				Index.Remove(State->BatchAssets[1]);
			}
			// Public submissions capture the old version; the consumer sees the current version after release.
			State->SetPackageHash(FIoHash::HashBuffer("old", 3));
			if (State->bQuantized)
			{
				Index.AddQuantized(State->Asset, State->OldCodes, TEXT("obsolete"), {}, Index.GetIndexId());
			}
			else
			{
				Index.Add(State->Asset, {0.0f, 1.0f}, TEXT("obsolete"), {}, Index.GetIndexId());
			}
			Index.MarkFailed(State->Asset, EAssetIndexFailureReason::PreProcessor, Index.GetIndexId());
			Index.MarkFailed(State->Asset, EAssetIndexFailureReason::Provider, Index.GetIndexId());
			State->SetPackageHash(State->CurrentHash);
			FAssetData Marker = State->Asset;
			Marker.AssetName = FName("CompletionMarker");
			Index.MarkFailed(Marker, EAssetIndexFailureReason::Provider, Index.GetIndexId());
			State->bReleaseWorker = true;
			State->Phase = 2;
			return false;
		}
		if (State->Phase == 2)
		{
			if (Index.GetCachedIndexStats().FailedCount == 0)
			{
				return false;
			}
			TestFalse(TEXT("Consumer gate released before its deadline"), State->bWorkerTimedOut.load());
			if (State->bPermissions)
			{
				State->Phase = 7;
				Index.SearchAsync(TEXT("late result"), {1.0f, 0.0f}, 1, {}, TNumericLimits<float>::Max(),
					[State](TArray<FHybridSearchResult>&& Results) { State->ResultCount = Results.Num(); });
				return false;
			}
			TestEqual(TEXT("Old permanent failure is discarded"), Index.GetCachedIndexStats().PreProcessorFailedCount, 0);
			TestEqual(TEXT("Only the current completion marker fails"), Index.GetCachedIndexStats().FailedCount, 1);
			if (State->bBatchReplacements)
			{
				TestEqual(TEXT("Batch replacements and removal retain vector membership"), Index.GetCachedIndexStats().VectorCount, 32);
				TestEqual(TEXT("Text batches flush before the removal barrier"), Index.GetCachedIndexStats().BM25Count, 32);
				State->PendingSearches = 3;
				for (const TPair<FString, int32>& Query : TArray<TPair<FString, int32>>{{TEXT("obsolete"), 0}, {TEXT("replacement"), 30}, {TEXT("finalword"), 1}})
				{
					Index.SearchAsync(Query.Key, {}, 64, {}, TNumericLimits<float>::Max(),
						[this, State, Expected = Query.Value](TArray<FHybridSearchResult>&& Results)
						{
							TestEqual(TEXT("Queued replacement search membership matches command order"), Results.Num(), Expected);
							--State->PendingSearches;
						});
				}
				State->Phase = 4;
				return false;
			}
			Index.Unload();
			State->Phase = 3;
			return false;
		}
		if (State->Phase == 4)
		{
			return State->PendingSearches == 0;
		}
		if (IFileManager::Get().FileSize(*State->Path) <= State->EmptyCacheBytes)
		{
			return false;
		}
		FAssetSearchCache Saved;
		FAssetSearchCachePolicy SavedPolicy;
		if (!TestTrue(TEXT("Open saved current result"), Saved.Open(State->Path, SavedPolicy)))
		{
			return true;
		}
		FAssetSearchCache::FReadCursor Cursor;
		TArray<FAssetSearchCacheRecord> Records;
		TestTrue(TEXT("Read saved result"), Saved.ReadBatch(Cursor, [](int64) { return true; }, Records));
		if (TestEqual(TEXT("Exactly one result remains"), Records.Num(), 1))
		{
			TestTrue(TEXT("Current embedding survives late old result"), Records[0].Vector == State->CurrentVector);
			TestTrue(TEXT("Current term frequencies survive late old result"), Records[0].Text == State->CurrentText);
			TestTrue(TEXT("Persisted hash identifies the captured version"), Records[0].PackageHash == State->CurrentHash);
			TestFalse(TEXT("Old failure cannot mark the current cached result"), Records[0].bPermanentFailure);
		}
		return true;
	};
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(MoveTemp(Update)));
	return true;
}
}

#endif
