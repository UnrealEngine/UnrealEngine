// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchIndexCommandlet.h"

#include "AssetProcessorManager.h"
#include "AssetProcessors/AssetProcessorUtils.h"
#include "HybridSearchIndex.h"
#include "ISemanticSearchModule.h"
#include "SemanticSearchDerivedDataBuilder.h"
#include "SemanticSearchModule.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Async/TaskGraphInterfaces.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheRecord.h"
#include "Dom/JsonObject.h"
#include "HAL/ConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Interfaces/IAssetProcessor.h"
#include "Interfaces/IEmbeddingProvider.h"
#include "Memory/SharedBuffer.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderCompiler.h"
#include "Containers/Ticker.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogSemanticSearchCommandlet, Log, All);

namespace UE::SemanticSearch::Private
{

/** One decoded leaf entry from an -EmbeddingJsonFile export. */
struct FEmbeddingJsonEntry
{
	FString AssetPath;
	FString Caption;
	TArray<FString> Tags;
	TArray<float> Embedding;
};

/**
 * Recursively walks a JSON tree collecting leaf objects (any object containing "asset_path") into
 * FEmbeddingJsonEntry records.
 */
static void CollectEmbeddingJsonEntries(const TSharedRef<FJsonObject>& Node, TArray<FEmbeddingJsonEntry>& OutEntries)
{
	FString AssetPath;
	if (Node->TryGetStringField(TEXT("asset_path"), AssetPath))
	{
		FEmbeddingJsonEntry Entry;
		Entry.AssetPath = AssetPath;
		Node->TryGetStringField(TEXT("caption"), Entry.Caption);

		const TArray<TSharedPtr<FJsonValue>>* TagsArray;
		if (Node->TryGetArrayField(TEXT("tags"), TagsArray))
		{
			for (const TSharedPtr<FJsonValue>& Val : *TagsArray)
			{
				FString Tag;
				if (Val->TryGetString(Tag))
				{
					Entry.Tags.Add(MoveTemp(Tag));
				}
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* EmbeddingArray;
		if (Node->TryGetArrayField(TEXT("embedding"), EmbeddingArray))
		{
			Entry.Embedding.Reserve(EmbeddingArray->Num());
			for (const TSharedPtr<FJsonValue>& Val : *EmbeddingArray)
			{
				double Component = 0.0;
				if (Val->TryGetNumber(Component))
				{
					Entry.Embedding.Add(static_cast<float>(Component));
				}
			}
		}

		OutEntries.Add(MoveTemp(Entry));
		return; // Leaves (objects with an asset_path) don't nest further.
	}

	for (const auto& Pair : Node->Values)
	{
		const TSharedPtr<FJsonObject>* ChildObject;
		if (Pair.Value.IsValid() && Pair.Value->TryGetObject(ChildObject) && ChildObject->IsValid())
		{
			CollectEmbeddingJsonEntries(ChildObject->ToSharedRef(), OutEntries);
		}
	}
}

/**
 * Writes DDC records for a batch of precomputed caption+tags+embedding entries, without invoking
 * any IAssetProcessor content-extraction. Cache keys are generated with the same 
 * FSemanticSearchBuildCacheTask::GenerateCacheKey used by the normal pipeline, so a later ordinary 
 * indexing run will get DDC cache hits for these assets instead of regenerating their captions/embeddings.
 */
static int32 RunEmbeddingJsonImportMode(const FString& JsonFilePath)
{
	using namespace UE::DerivedData;

	FString FileContents;
	if (!FFileHelper::LoadFileToString(FileContents, *JsonFilePath))
	{
		UE_LOG(LogSemanticSearchCommandlet, Error, TEXT("Failed to load embedding JSON file: %s"), *JsonFilePath);
		return 1;
	}

	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContents);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		UE_LOG(LogSemanticSearchCommandlet, Error, TEXT("Failed to parse embedding JSON file: %s"), *JsonFilePath);
		return 1;
	}

	TArray<FEmbeddingJsonEntry> Entries;
	CollectEmbeddingJsonEntries(Root.ToSharedRef(), Entries);
	UE_LOG(LogSemanticSearchCommandlet, Log, TEXT("Loaded %d entries from %s"), Entries.Num(), *JsonFilePath);

	TSharedPtr<IEmbeddingProvider> Provider = ISemanticSearchModule::Get().GetEmbeddingProvider();
	if (!Provider)
	{
		UE_LOG(LogSemanticSearchCommandlet, Error, TEXT("-EmbeddingJsonFile specified but no embedding provider is registered"));
		return 1;
	}
	const int32 ExpectedDimension = Provider->GetEmbeddingDimension();

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

	int32 NumNotFound = 0;
	int32 NumNoProcessor = 0;
	int32 NumBadDimension = 0;
	int32 NumBadKey = 0;

	TArray<FCachePutRequest> PutRequests;
	PutRequests.Reserve(Entries.Num());

	for (const FEmbeddingJsonEntry& Entry : Entries)
	{
		// Tolerate asset paths exported without the leading '/' (e.g. "Game/Music/Foo.Foo").
		const FString NormalizedAssetPath = Entry.AssetPath.StartsWith(TEXT("/")) ? Entry.AssetPath : (TEXT("/") + Entry.AssetPath);

		// Keep only the package path: drop a redundant ".ObjectName" suffix
		// (e.g. "/Game/Music/Foo.Foo" -> "/Game/Music/Foo") and resolve by package
		// name so the object name doesn't need to be reconstructed.
		FString PackagePath = NormalizedAssetPath;
		int32 DotIndex = INDEX_NONE;
		if (PackagePath.FindChar(TEXT('.'), DotIndex))
		{
			PackagePath.LeftInline(DotIndex);
		}

		TArray<FAssetData> FoundAssets;
		AssetRegistry.GetAssetsByPackageName(FName(*PackagePath), FoundAssets);
		if (FoundAssets.IsEmpty())
		{
			UE_LOG(LogSemanticSearchCommandlet, Warning, TEXT("Skipping unknown asset path: %s"), *Entry.AssetPath);
			++NumNotFound;
			continue;
		}

		if (FoundAssets.Num() > 1)
		{
			UE_LOG(LogSemanticSearchCommandlet, Warning, TEXT("Multiple assets found in package '%s' for asset path '%s'; using '%s'"),
				*PackagePath, *Entry.AssetPath, *FoundAssets[0].AssetName.ToString());
		}

		const FAssetData AssetData = FoundAssets[0];

		TSharedPtr<IAssetProcessor> Processor = FAssetProcessorManager::Get().GetProcessorForAsset(AssetData);
		if (!Processor)
		{
			UE_LOG(LogSemanticSearchCommandlet, Warning, TEXT("Skipping asset with no registered processor: %s"), *Entry.AssetPath);
			++NumNoProcessor;
			continue;
		}

		if (Entry.Embedding.Num() != ExpectedDimension)
		{
			UE_LOG(LogSemanticSearchCommandlet, Error, TEXT("Skipping asset with embedding dimension mismatch (got %d, expected %d): %s"),
				Entry.Embedding.Num(), ExpectedDimension, *Entry.AssetPath);
			++NumBadDimension;
			continue;
		}

		const FCacheKey Key = FSemanticSearchBuildCacheTask::GenerateCacheKey(AssetData, Processor.ToSharedRef());
		if (Key.Bucket.IsNull())
		{
			UE_LOG(LogSemanticSearchCommandlet, Warning, TEXT("Skipping asset with unresolvable cache key: %s"), *Entry.AssetPath);
			++NumBadKey;
			continue;
		}

		FCaptionDerivedData CaptionDerivedData;
		CaptionDerivedData.Caption = Entry.Caption;
		CaptionDerivedData.Keywords = Entry.Tags;

		FEmbeddingDerivedData EmbeddingDerivedData;
		EmbeddingDerivedData.Embedding = Entry.Embedding;

		FCacheRecordBuilder RecordBuilder(Key);
		{
			TArray<uint8> Buffer;
			FMemoryWriter Writer(Buffer);
			SerializeCaption(CaptionDerivedData, Writer);
			RecordBuilder.AddValue(GetCaptionDatachunkId(), MakeSharedBufferFromArray(MoveTemp(Buffer)));
		}
		{
			TArray<uint8> Buffer;
			FMemoryWriter Writer(Buffer);
			SerializeEmbedding(EmbeddingDerivedData, Writer);
			RecordBuilder.AddValue(GetEmbeddingDatachunkId(), MakeSharedBufferFromArray(MoveTemp(Buffer)));
		}

		PutRequests.Add(FCachePutRequest{ FSharedString(AssetData.GetObjectPathString()), RecordBuilder.Build(), GetCachePolicy() | ECachePolicy::SkipData });
	}

	std::atomic<int32> NumSucceeded = 0;
	std::atomic<int32> NumFailed = 0;

	// Split into chunks of at most MaxDDCBatchSize to avoid Zen server timeouts on large batches.
	constexpr int32 MaxDDCBatchSize = 5000;
	FRequestOwner Owner(EPriority::Normal);
	for (int32 ChunkStart = 0; ChunkStart < PutRequests.Num(); ChunkStart += MaxDDCBatchSize)
	{
		const int32 ChunkCount = FMath::Min(MaxDDCBatchSize, PutRequests.Num() - ChunkStart);
		FRequestBarrier Barrier(Owner);
		GetCache().Put(MakeArrayView(PutRequests.GetData() + ChunkStart, ChunkCount), Owner,
			[&NumSucceeded, &NumFailed](FCachePutResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					++NumSucceeded;
				}
				else
				{
					++NumFailed;
					UE_LOG(LogSemanticSearchCommandlet, Warning, TEXT("Failed to store DDC record for: %s"), *Response.Name);
				}
			});
	}
	Owner.Wait();

	UE_LOG(LogSemanticSearchCommandlet, Log,
		TEXT("Embedding JSON import complete: %d parsed, %d written, %d DDC failures, %d unknown-asset, %d no-processor, %d bad-dimension, %d bad-key"),
		Entries.Num(), NumSucceeded.load(), NumFailed.load(), NumNotFound, NumNoProcessor, NumBadDimension, NumBadKey);

	return NumFailed.load() > 0 ? 1 : 0;
}

} // namespace UE::SemanticSearch::Private

USemanticSearchIndexCommandlet::USemanticSearchIndexCommandlet()
{
	// IsClient=true allocates a real FScene, required for SceneCapture2D / FAssetPreviewScene to
	// render headlessly when the slow path dispatches CaptureVisuals. Caller must additionally pass
	// -AllowCommandletRendering on the command line.
	IsClient = true;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 USemanticSearchIndexCommandlet::Main(const FString& Params)
{
	using namespace UE::SemanticSearch;

	LogSemanticSearch.SetVerbosity(ELogVerbosity::Verbose);
	LogSemanticSearchCommandlet.SetVerbosity(ELogVerbosity::Verbose);

	// Parse timeout (default 4 hours)
	int32 TimeoutSeconds = 14400;
	FParse::Value(*Params, TEXT("-Timeout="), TimeoutSeconds);

	// Parse -SlowPath=<off|fallback|force>. Default: off (fast-only).
	FString SlowPathArg;
	ESlowPathMode SlowPathMode = ESlowPathMode::Disabled;
	const TCHAR* SlowPathLabel = TEXT("off");
	if (FParse::Value(*Params, TEXT("-SlowPath="), SlowPathArg))
	{
		if (SlowPathArg.Equals(TEXT("fallback"), ESearchCase::IgnoreCase))
		{
			SlowPathMode = ESlowPathMode::Fallback;
			SlowPathLabel = TEXT("fallback");
		}
		else if (SlowPathArg.Equals(TEXT("force"), ESearchCase::IgnoreCase))
		{
			SlowPathMode = ESlowPathMode::Force;
			SlowPathLabel = TEXT("force");
		}
		else if (!SlowPathArg.Equals(TEXT("off"), ESearchCase::IgnoreCase))
		{
			UE_LOGF(LogSemanticSearchCommandlet, Warning, "Unrecognised -SlowPath=%ls; defaulting to off", *SlowPathArg);
		}
	}

	UE_LOGF(LogSemanticSearchCommandlet, Log, "SemanticSearchIndex commandlet starting (timeout=%ds, slowPath=%ls)",
		TimeoutSeconds, SlowPathLabel);

	// Parse -EmbeddingJsonFile=<path>: bulk-seed the DDC with precomputed caption/tags/embedding
	// records read from a local JSON export, without invoking any IAssetProcessor content-extraction
	// or IEmbeddingProvider network call.
	// Expected format, an object nested by package path (nesting above the leaves is optional but,
	// if present, is expected to mirror the asset_path):
	//
	//   {
	//       "Game": {
	//           "Music": {
	//               "mx_v1_amb_chord-a_long-pad_01.mx_v1_amb_chord-a_long-pad_01": {
	//                   "asset_path": "/Game/Music/mx_v1_amb_chord-a_long-pad_01.mx_v1_amb_chord-a_long-pad_01",
	//                   "caption": "An atmospheric pad sound with a mellow chord progression.",
	//                   "tags": ["ambient", "chord", "long pad", "synth"],
	//                   "embedding": [0.0123, -0.441, 0.0768, "... one float per embedding dimension ..."]
	//               }
	//           }
	//       }
	//   }
	FString EmbeddingJsonFile;
	if (FParse::Value(*Params, TEXT("-EmbeddingJsonFile="), EmbeddingJsonFile))
	{
		// 1. Wait for asset registry to finish scanning — needed to resolve FAssetData per entry.
		UE_LOG(LogSemanticSearchCommandlet, Log, TEXT("Waiting for asset registry..."));
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().SearchAllAssets(/*bSynchronousSearch=*/true);
		UE_LOG(LogSemanticSearchCommandlet, Log, TEXT("Asset registry loaded"));

		return Private::RunEmbeddingJsonImportMode(EmbeddingJsonFile);
	}

	// 1. Wait for asset registry to finish scanning
	UE_LOGF(LogSemanticSearchCommandlet, Log, "Waiting for asset registry...");
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	AssetRegistry.SearchAllAssets(/*bSynchronousSearch=*/true);
	UE_LOGF(LogSemanticSearchCommandlet, Log, "Asset registry loaded");

	FAssetProcessorManager::Get().SetSlowPathMode(SlowPathMode);

	// 2. Kick off full indexing
	ISemanticSearchModule& Module = ISemanticSearchModule::Get();
	Module.IndexAllAssets(/*bForceBuild=*/true);

	// 3. Pump engine systems until indexing completes or timeout
	const double StartTime = FPlatformTime::Seconds();
	const float DeltaTime = 0.05f;

	UE_LOGF(LogSemanticSearchCommandlet, Log, "Indexing in progress, pumping engine systems...");

	while (Module.IsIndexingInProgress())
	{
		const double Elapsed = FPlatformTime::Seconds() - StartTime;
		if (Elapsed > static_cast<double>(TimeoutSeconds))
		{
			UE_LOGF(LogSemanticSearchCommandlet, Error, "Indexing timed out after %d seconds", TimeoutSeconds);
			Module.CancelIndexing();
			FHybridSearchIndex::Get().StopCommandQueue();
			return 1;
		}

		// Drain async asset compilation (static meshes, skeletal meshes, textures) so slow-path
		// renders see fully-built data instead of compiling placeholders.
		FAssetCompilingManager::Get().ProcessAsyncTasks();

		// Drain async shader compilation; CaptureVisuals' SceneCapture2D needs shaders ready.
		if (GShaderCompilingManager)
		{
			GShaderCompilingManager->ProcessAsyncResults(false, false);
		}

		// Tick HTTP so embedding requests complete
		FHttpModule::Get().GetHttpManager().Tick(DeltaTime);

		// Tick async tasks (DDC, FCaptureVisuals callbacks scheduled via FTSTicker, etc.)
		FTSTicker::GetCoreTicker().Tick(DeltaTime);

		// Process game-thread tasks dispatched via AsyncTask(ENamedThreads::GameThread, ...)
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);

		FPlatformProcess::Sleep(DeltaTime);
	}

	const double ElapsedTotal = FPlatformTime::Seconds() - StartTime;

	// Log final stats
	FSemanticSearchIndexStats Stats = FHybridSearchIndex::Get().GetCachedIndexStats();
	UE_LOGF(LogSemanticSearchCommandlet, Log, "Indexing complete in %.1fs (vector: %d, BM25: %d, failed: %d, preprocessor-rejected: %d)",
		ElapsedTotal, Stats.VectorCount, Stats.BM25Count, Stats.FailedCount, Stats.PreProcessorFailedCount);

	// 4. Drain the command queue and shut down
	FHybridSearchIndex::Get().StopCommandQueue();
	return 0;
}
