// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetCollection.h"
#include "ContainerLoadTask.h"
#include "IoStoreDependencyViewer.h"
#include "IoStoreLoader.h"
#include "IoStoreReaderZenBuild.h"

#include "CoreMinimal.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "IO/IoChunkId.h"
#include "IO/IoContainerHeader.h"
#include "IO/IoContainerId.h"
#include "IO/IoContainerMeta.h"
#include "IO/IoDispatcher.h"
#include "Misc/AES.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "Serialization/LargeMemoryReader.h"

/**
 * Per-container load task for the on-demand TOC (.uondemandtoc) path.
 *
 * Unlike FContainerLoadTask (.utoc path), this one does not own an
 * IoStoreReaderAdapter or run on the parallel task pool. V1 and V2 on-demand
 * TOCs are loaded sequentially within their own outer task, and the
 * per-container view (ChunkIds / ChunkEntries / TagSets / ContainerHeaderChunk)
 * is already fully resolved by the V1/V2 reader before this task runs.
 *
 * The class encapsulates the per-container state (DisplayContainerName,
 * LocalAssets, LocalChunkMap) and the work that operates on it. A single
 * templated `LoadFromView` is the entry point — kept inline so V1 and V2
 * ContainerView shapes both instantiate.
 */
class FOnDemandContainerLoadTask
{
public:
	FOnDemandContainerLoadTask(
		FString InContainerName,
		FString InDirectoryPath,
		const FContainerLoadCloudContext& InCloudContext);

	/**
	 * Build per-container assets from the on-demand container view, register
	 * them with the collection, resolve TagSets, then read the container
	 * header (either the embedded one in the view or a sibling-zen fetch in
	 * partial-download mode) and feed it through
	 * FAssetCollection::ProcessContainerHeader.
	 */
	template<typename ContainerViewT>
	void LoadFromView(
		const ContainerViewT& ContainerView,
		FAssetCollection& Assets,
		const TSharedPtr<FIoContainerMetaReader>& MetaReader);

	const FString& GetContainerName() const { return ContainerName; }

private:
	// Fetch the container header chunk from a sibling .utoc via zen.exe when
	// the on-demand TOC view didn't carry an embedded ContainerHeaderChunk.
	// Returns an empty buffer if the fetch failed or partial downloads aren't
	// configured.
	FIoBuffer FetchHeaderViaSiblingZen(const FIoChunkId& ContainerHeaderChunkId) const;

	// Deserialize the container header buffer and call
	// FAssetCollection::ProcessContainerHeader on success.
	void DeserializeAndProcessHeader(
		const FIoBuffer& ContainerHeaderData,
		FAssetCollection& Assets,
		const TSharedPtr<FIoContainerMetaReader>& MetaReader);

	FString ContainerName;          // bare base ("pakchunk100iad-WindowsClient")
	FString DisplayContainerName;   // with extension ("pakchunk100iad-WindowsClient.uondemandtoc")
	FString DirectoryPath;
	FContainerLoadCloudContext CloudContext;

	// Per-container assets built in LoadFromView and consumed by
	// RegisterContainerAssets / DeserializeAndProcessHeader.
	TArray<TSharedPtr<FIoStoreAssetInfo>> LocalAssets;
	TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>> LocalChunkMap;
};

template<typename ContainerViewT>
void FOnDemandContainerLoadTask::LoadFromView(
	const ContainerViewT& ContainerView,
	FAssetCollection& Assets,
	const TSharedPtr<FIoContainerMetaReader>& MetaReader)
{
	if (ContainerView.ChunkIds.Num() != ContainerView.ChunkEntries.Num())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "  Container %ls has mismatched ChunkIds (%d) and ChunkEntries (%d) counts",
			*ContainerName, ContainerView.ChunkIds.Num(), ContainerView.ChunkEntries.Num());
		return;
	}

	// Build the per-container asset list off-lock, then publish in one batch
	// (same rationale as the .utoc path: avoids ChunkCount global-lock round
	// trips per container). MetaReader lookups are read-only on a TSharedPtr
	// that's stable post-load, so safe to call without the lock held.
	const int32 NumChunks = ContainerView.ChunkIds.Num();
	LocalAssets.Reserve(NumChunks);

	for (int32 Idx = 0; Idx < NumChunks; ++Idx)
	{
		const FIoChunkId& ChunkId = ContainerView.ChunkIds[Idx];
		const auto& ChunkEntry = ContainerView.ChunkEntries[Idx];

		TSharedPtr<FIoStoreAssetInfo> Asset = MakeShared<FIoStoreAssetInfo>();
		Asset->ChunkId = ChunkId;
		Asset->ContainerName = DisplayContainerName;
		Asset->Size = ChunkEntry.RawSize;
		Asset->CompressedSize = ChunkEntry.EncodedSize;
		Asset->bIsCompressed = (ChunkEntry.RawSize != ChunkEntry.EncodedSize);

		if (MetaReader.IsValid())
		{
			TUtf8StringBuilder<256> FilenameBuilder;
			FUtf8StringView ResolvedContainerName;
			FUtf8StringView Filename = MetaReader->GetFilename(ChunkId, FilenameBuilder, ResolvedContainerName);
			if (!Filename.IsEmpty())
			{
				Asset->FileName = FString(Filename);
			}
		}

		if (Asset->FileName.IsEmpty())
		{
			Asset->FileName = FString::Printf(TEXT("Chunk_%s"), *LexToString(ChunkId));
		}

		LocalAssets.Add(MoveTemp(Asset));
	}

	// TagSets carry container-local tags (e.g. "BR_CORE", "STW") whose Offset/Count
	// slice into TagSetIndices, where each value is a package index into LocalAssets.
	// Resolve once here while we still hold the per-container view; the Tags field
	// flows out through the existing JSON export and search.
	const uint32 NumTagSetIndices = (uint32)ContainerView.TagSetIndices.Num();
	for (const auto& TagSet : ContainerView.TagSets)
	{
		FUtf8StringView TagView = ContainerView.Header.GetString(TagSet.Tag);
		if (TagView.IsEmpty())
		{
			continue;
		}
		// Bounds check before any uint32 add to avoid an Offset+Count wrap producing a
		// false-pass EndIdx <= Num. Data is engine-generated and effectively trusted,
		// but cheap defense against future malformed TOCs.
		if (TagSet.Offset > NumTagSetIndices || TagSet.Count > NumTagSetIndices - TagSet.Offset)
		{
			continue;
		}
		FString TagString(TagView);
		const uint32 EndIdx = TagSet.Offset + TagSet.Count;
		for (uint32 i = TagSet.Offset; i < EndIdx; ++i)
		{
			const uint32 PkgIdx = ContainerView.TagSetIndices[i];
			if (PkgIdx < (uint32)LocalAssets.Num())
			{
				LocalAssets[PkgIdx]->Tags.Add(TagString);
			}
		}
	}

	// Per-container chunkId map for FAssetCollection::ProcessContainerHeader.
	LocalChunkMap.Reserve(LocalAssets.Num());
	for (const TSharedPtr<FIoStoreAssetInfo>& Asset : LocalAssets)
	{
		LocalChunkMap.Add(Asset->ChunkId, Asset);
	}

	Assets.RegisterContainerAssets(DisplayContainerName, MoveTemp(LocalAssets), LocalChunkMap);

	FIoBuffer ContainerHeaderData;
	if (ContainerView.ContainerHeaderChunk.GetSize() > 0)
	{
		ContainerHeaderData = ContainerView.ContainerHeaderChunk;
	}
	else
	{
		const FIoChunkId ContainerHeaderChunkId = CreateIoChunkId(ContainerView.Header.ContainerId().Value(), 0, EIoChunkType::ContainerHeader);
		ContainerHeaderData = FetchHeaderViaSiblingZen(ContainerHeaderChunkId);
	}

	if (ContainerHeaderData.GetSize() > 0)
	{
		DeserializeAndProcessHeader(ContainerHeaderData, Assets, MetaReader);
	}
	else
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "    %ls: No container header data available. Dependency data will be missing.", *ContainerName);
	}
}
