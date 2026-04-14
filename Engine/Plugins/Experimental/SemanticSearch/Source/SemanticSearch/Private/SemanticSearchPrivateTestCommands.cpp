// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"
#include "TextIndex/BM25Index.h"
#include "HybridSearchIndex.h"
#include "AssetProcessorManager.h"
#include "AssetProcessors/AssetProcessorUtils.h"
#include "ISemanticSearchModule.h"
#include "RemoteEmbeddingProvider.h"
#include "HAL/ConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "AssetRegistry/AssetRegistryModule.h"

namespace UE::SemanticSearch::Private
{

static FAutoConsoleCommand BM25IndexStatsCommand(
	// TEXT("SemanticSearch.BM25IndexStats"),
	// TEXT("Print BM25 index memory usage and posting list stats."),
	// FConsoleCommandDelegate::CreateLambda([]()
	// {
	// 	FBM25Index& BM25Index = FHybridSearchIndex::Get().GetBM25Index();
	// 	FBM25Index::FStats Stats = BM25Index.GetStats();

	// 	UE_LOGF(LogSemanticSearch, Log, "=== BM25 Index Stats ===");
	// 	UE_LOGF(LogSemanticSearch, Log, "Documents:           %lld", Stats.NumDocuments);
	// 	UE_LOGF(LogSemanticSearch, Log, "Unique tokens:       %lld", Stats.NumUniqueTokens);
	// 	UE_LOGF(LogSemanticSearch, Log, "Total token count:   %lld", Stats.TotalTokenCount);
	// 	UE_LOGF(LogSemanticSearch, Log, "Total posting entries: %lld", Stats.TotalPostingEntries);
	// 	UE_LOGF(LogSemanticSearch, Log, "Posting list size:   min=%d  max=%d  avg=%.1f",
	// 		Stats.MinPostingListSize, Stats.MaxPostingListSize, Stats.AvgPostingListSize);
	// 	UE_LOGF(LogSemanticSearch, Log, "Estimated memory:    %.2f KB (%.2f MB)",
	// 		Stats.EstimatedMemoryBytes / 1024.0, Stats.EstimatedMemoryBytes / (1024.0 * 1024.0));
	// })
);

static FAutoConsoleCommand BuildJobsStatsCommand(
	// TEXT("SemanticSearch.BuildJobsStats"),
	// TEXT("Print the number of cached build tasks and their memory usage."),
	// FConsoleCommandDelegate::CreateLambda([]()
	// {
	// 	FAssetProcessorManager& Manager = FAssetProcessorManager::Get();
	// 	const int32 NumJobs = Manager.GetNumBuildJobs();
	// 	const SIZE_T AllocatedSize = Manager.GetBuildJobsAllocatedSize();

	// 	UE_LOGF(LogSemanticSearch, Log, "=== BuildsJobs Stats ===");
	// 	UE_LOGF(LogSemanticSearch, Log, "Cached tasks:    %d", NumJobs);
	// 	UE_LOGF(LogSemanticSearch, Log, "TStripedMap alloc: %.2f KB (%.2f MB)",
	// 		AllocatedSize / 1024.0, AllocatedSize / (1024.0 * 1024.0));
	// })
);

}
