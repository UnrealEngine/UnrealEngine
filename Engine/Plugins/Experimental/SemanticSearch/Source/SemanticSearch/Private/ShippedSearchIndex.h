// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "IO/IoHash.h"
#include "Tasks/Task.h"

struct FAssetData;

namespace UE::SemanticSearch::Private
{

/**
 * A shipped search index is a read-only file that ships with a cooked editor, so its assets are searchable
 * without indexing them locally. The SemanticSearchIndex commandlet writes it from DDC
 * (-ExportShippedIndex), and the module adds its records to FHybridSearchIndex on startup.
 *
 * The file holds records, not a serialized FAISS or BM25 index, so a release that changes a few assets
 * changes only a few byte ranges of the file. Launcher patches then download only those ranges.
 */
struct FShippedIndexHeader
{
	/** Hash of the PQ codebook the codes were encoded with. */
	FIoHash CodebookHash;
	int32 Dimension = 0;
	/** Bytes of PQ code per record. */
	int32 CodeSize = 0;
	/** IEmbeddingProvider::GetConfigHash of the provider that produced the embeddings. */
	uint32 ProviderConfigHash = 0;
};

struct FShippedIndexRecord
{
	FString ObjectPath;
	TArray<uint8> Codes;
	FString Caption;
	TArray<FString> Keywords;
};

/** <ProjectConfigDir>/SemanticSearch/ShippedSearchIndex.bin */
FString GetShippedIndexPath();

/** Byte range of one record in the file. */
struct FShippedIndexRecordRange
{
	int64 Offset = 0;
	int32 Size = 0;
};

bool WriteShippedIndex(const FString& Path, const FShippedIndexHeader& Header, TConstArrayView<FShippedIndexRecord> Records);
/** @param OutRecordRanges Optional. Receives the byte range of each record, in the order of OutRecords. */
bool ReadShippedIndex(const FString& Path, FShippedIndexHeader& OutHeader, TArray<FShippedIndexRecord>& OutRecords,
	TArray<FShippedIndexRecordRange>* OutRecordRanges = nullptr);

/**
 * Orders records so the file keeps the byte layout of the previous export: records already in Previous
 * keep their relative order, and new records go at the end sorted by object path.
 */
void OrderLikePreviousIndex(TConstArrayView<FShippedIndexRecord> Previous, TArray<FShippedIndexRecord>& InOutRecords);

/**
 * Starts adding the records of the shipped index file to FHybridSearchIndex on a worker thread, once Prerequisite
 * is done. Skips the file if it was encoded with a different codebook or dimension than the live index, and skips
 * records whose asset is missing from the asset registry. Then removes cooked assets that an older shipped file left
 * in the cache. Call it on the game thread.
 */
UE::Tasks::FTask LaunchAddShippedIndex(int32 ExpectedDimension, const UE::Tasks::FTask& Prerequisite);

/**
 * Reads the caption and keywords of the asset's record in the shipped index, if the last load added one for it.
 * The index doesn't keep caption text, and cooked assets can't be captioned locally, so this is where shipped assets
 * get theirs. Reads the record from the file. Any thread.
 */
bool TryGetShippedCaption(const FAssetData& Asset, FString& OutCaption, TArray<FString>& OutKeywords);

}
