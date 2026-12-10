// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Compression/OodleDataCompression.h"
#include "IoStoreShaderLibraryProcessor.h"
#include "ShaderCodeArchive.h"

#include <atomic>

class IShaderRuntimeGroupCompression;

namespace UE::IoStore::Private
{

struct FShaderRuntimeRuntimeGroupCompressionStats
{
	std::atomic<uint64> AccumulatedOriginal{0};
	std::atomic<uint64> AccumulatedRGC{0};
	std::atomic<uint64> AccumulatedUnclustered{0};
	std::atomic<uint64> AccumulatedClustered{0};
	std::atomic<uint64> AccumulatedRows{0};
	std::atomic<uint64> AccumulatedColumns{0};
	std::atomic<uint64> ColumnGroupsDeclined{0};
};

TArray<uint8> DecompressGroupedShaders(
	const FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader,
	const FIoStoreShaderGroupEntry& Group,
	const FSerializedShaderArchiveBuffer& SerializedShaders,
	int32& OutSmallestShaderInGroupByOrdinal);

void CompressShaderGroupRuntimes(
	IShaderRuntimeGroupCompression* GroupCompression,
	FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader,
	FIoStoreShaderGroupEntry& Group,
	FShaderRuntimeRuntimeGroupCompressionStats& Stats,
	TArray<uint8>& UncompressedGroupMemory);

void ClusterShaderGroup(
	IShaderRuntimeMaterializer* Materializer,
	FShaderRuntimeCanonicalTable* CanonicalTable,
	FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader,
	FIoStoreShaderGroupEntry& Group,
	FShaderRuntimeRuntimeGroupCompressionStats& Stats,
	TArray<uint8>& UncompressedGroupMemory);

void LayoutShaderGroupColumns(
	IShaderRuntimeMaterializer* Materializer,
	FShaderRuntimeCanonicalTable* CanonicalTable,
	FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader,
	FIoStoreShaderGroupEntry& Group,
	FShaderRuntimeRuntimeGroupCompressionStats& Stats,
	TArray<uint8>& UncompressedGroupMemory);

bool PrecomputeShaderGroupContainerHashes(
	IShaderRuntimeMaterializer* Materializer,
	FShaderRuntimeCanonicalTable* CanonicalTable,
	const FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader,
	const FIoStoreShaderGroupEntry& Group,
	TArray<uint8>& UncompressedGroupMemory);

TArray<uint8> CompressShaderGroup(
	const uint8* UncompressedGroupMemory,
	const FIoStoreShaderGroupEntry& Group,
	FOodleDataCompression::ECompressor InOodleCompressor,
	FOodleDataCompression::ECompressionLevel InOodleLevel);

TArray<uint8> CompressShaderGroupWithDictionary(
	const TArray<uint8>& UncompressedGroupMemory,
	const TArray<uint8>& Dictionary,
	FOodleDataCompression::ECompressionLevel InOodleLevel);

void DematerializeArchiveShaders(
	IShaderRuntimeMaterializer* Materializer,
	FShaderRuntimeCanonicalTable* CanonicalTable,
	const FSerializedShaderArchiveBuffer& SourceSerializedShaders,
	FSerializedShaderArchiveBuffer& DestSerializedShaders);

void DematerializeSurveyArchive(
	IShaderRuntimeMaterializer* Materializer,
	const FSerializedShaderArchiveBuffer& Archive,
	TArrayView<FShaderRuntimeCanonicalTable*> WorkerTables,
	int32 NumWorkers);

void SurveyClusterShapesArchive(
	IShaderRuntimeMaterializer* Materializer,
	FShaderRuntimeCanonicalTable* CommittedTable,
	const FSerializedShaderArchiveBuffer& Archive,
	TArrayView<FShaderRuntimeCanonicalTable*> WorkerTables,
	int32 NumWorkers);

void GatherDictionarySamples(
	const FSharedMaterializationContext& Context,
	const FSerializedShaderArchiveBuffer& Archive,
	const FIoStoreShaderCodeArchiveHeader& Header,
	int64 TargetBytes,
	bool bColumnGroups,
	TArray<TArray<uint8>>& OutSamples);

} // namespace UE::IoStore::Private
