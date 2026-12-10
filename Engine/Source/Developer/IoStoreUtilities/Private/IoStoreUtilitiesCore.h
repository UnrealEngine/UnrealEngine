// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Compression/OodleDataCompression.h"
#include "CookedPackageStore.h"
#include "ShaderLibrary/ShaderLibraryInput.h"
#include "IO/IoChunkEncoding.h"
#include "IO/IoChunkId.h"
#include "IO/IoContainerId.h"
#include "IO/IoContainerHeader.h"
#include "Hash/ShaderHash.h"
#include "IO/IoDispatcher.h"
#include "IoStoreChunkAssignment.h"
#include "IoStoreMiddleware.h"
#include "IoStoreWriter.h"
#include "Math/NumericLimits.h"
#include "Misc/KeyChainUtilities.h"
#include "PackageStoreOptimizer.h"
#include "Settings/ProjectPackagingSettings.h" // for EAssetRegistryWritebackMethod
#include "Serialization/AsyncLoading2.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"


#define IOSTORE_CPU_SCOPE(NAME) TRACE_CPUPROFILER_EVENT_SCOPE(IoStore##NAME);
#define IOSTORE_CPU_SCOPE_DATA(NAME, DATA) TRACE_CPUPROFILER_EVENT_SCOPE(IoStore##NAME);

namespace UE::IoStore::Private
{

struct FContainerTargetSpec;

struct FContainerSourceFile
{
	TArray<FZenBulkDataLookupTableEntry>	BulkDataLookupTable;
	TArray<FBulkDataSegment>			BulkDataSegments;
	FIoChunkId							ChunkId = FIoChunkId::InvalidChunkId;
	FString								NormalizedPath;
	FString								DestinationPath;
	bool								bNeedsCompression = false;
	bool								bNeedsEncryption = false;
};

struct FContainerSourceSpec
{
	uint32							ContainerChunkId = MAX_uint32;
	FName							Name;
	FString							OutputPath;
	FString							OptionalOutputPath;
	TArray<FContainerSourceFile>	SourceFiles;
	FString							PatchTargetFile;
	TArray<FString>					PatchSourceContainerFiles;
	FString							EncryptionKeyOverrideGuid;
	FString							EncryptionMethodOverride;
	bool							bGenerateDiffPatch = false;
	bool							bOnDemand = false;
	// Chunk assigner flagged this container as Individual Asset Download (IAD) content.
	bool							bIsIAD = false;
	FString							IADShaderRedirectContainer;
	bool							bUseChunkAssignment = false;
	bool							bCompress = false;
};

struct FCookedFileStatData
{
	enum EFileType
	{
		PackageHeader,
		PackageData,
		BulkData,
		OptionalBulkData,
		MemoryMappedBulkData,
		ShaderLibrary,
		Regions,
		OptionalSegmentPackageHeader,
		OptionalSegmentPackageData,
		OptionalSegmentBulkData,
		Invalid
	};

	int64 FileSize = 0;
	EFileType FileType = Invalid;
};

class FCookedFileStatMap
{
public:
	FCookedFileStatMap();

	FORCEINLINE int32 Num() const
	{
		return Map.Num();
	}

	void Add(const TCHAR* Path, int64 FileSize);

	const FCookedFileStatData* Find(FStringView NormalizedPath) const;

	using FVisitor = TFunction<void(const FString&, const FCookedFileStatData&)>;
	void IterateFiles(FVisitor&& Visit) const;

	const FCookedFileStatData::EFileType* FindFileTypeFromExtension(const FStringView& Extension) const;

private:

	TArray<TTuple<FString, FCookedFileStatData::EFileType>> Extensions;
	TMap<FString, FCookedFileStatData> Map;
};

enum class EFallbackOrderMode
{
	LoadOrder, // Default fallback ordering. Uses LoadOrder dependency ordering
	AlphabeticalClustered, // As above but clusters are sorted alphabetically at the end for improved patching stability
	Alphabetical // Pure alphabetical fallback ordering. Best for patching stability but not optimized to reduce seeks
};

struct FIoStoreOrderingOptions
{
	bool bClusterByOrderFilePriority = false;
	bool bAlphaSortClusterPackageLists = false;
	bool bPlaceShadersAtEnd = false;

	EFallbackOrderMode FallbackOrderMode = EFallbackOrderMode::LoadOrder;

	bool operator==(const FIoStoreOrderingOptions& Other) const
	{
		return (bClusterByOrderFilePriority == Other.bClusterByOrderFilePriority) &&
			(bAlphaSortClusterPackageLists == Other.bAlphaSortClusterPackageLists) &&
			(bPlaceShadersAtEnd == Other.bPlaceShadersAtEnd) &&
			(FallbackOrderMode == Other.FallbackOrderMode);
	}
};

uint32 GetTypeHash(const FIoStoreOrderingOptions& OrderingOptions);

struct FReleasedPackages
{
	TSet<FName> PackageNames;
	TMap<FPackageId, FName> PackageIdToName;
};

struct FFileOrderMap
{
	TMap<FName, int64> PackageNameToOrder;
	FString Name;
	int32 Priority;
	int32 Index;

	FFileOrderMap(int32 InPriority, int32 InIndex)
		: Priority(InPriority)
		, Index(InIndex)
	{
	}
};

struct FIoStoreArguments
{
	FString GlobalContainerPath;
	FString CookedDir;
	TArray<FContainerSourceSpec> Containers;
	FCookedFileStatMap CookedFileStatMap;
	TArray<FFileOrderMap> OrderMaps;
	FKeyChain KeyChain;
	FKeyChain PatchKeyChain;
	FString DLCPluginPath;
	FString DLCName;
	FString ReferenceChunkGlobalContainerFileName;
	FString ReferenceChunkChangesCSVFileName;
	FString ReferenceChunkAdditionalContainersPath;
	FString PatchInPlaceReferenceContainerPathOverride;
	FString PatchInPlaceReferenceAdditionalContainersPath;
	FString CsvPath;
	FKeyChain ReferenceChunkKeys;
	FKeyChain PatchInPlaceReferenceChunkKeys;
	FReleasedPackages ReleasedPackages;
	TUniquePtr<FCookedPackageStore> PackageStore;
	// Selected logical Stage names only. Destroy readers before their borrowed package-store client.
	TMap<FString, TUniquePtr<IShaderLibraryInput>> ShaderLibraryInputs;
	bool bHasSelectedShaderLibraryInputs = false;
	TUniquePtr<FIoBuffer> ScriptObjects;
	TArray<TUniquePtr<IIoStoreMiddleware>> Middlewares;
	FIoStoreOrderingOptions OrderingOptions;
	TMap<FString, FIoStoreOrderingOptions> OrderingOptionsOverrides;
	bool bSign = false;
	bool bRemapPluginContentToGame = false;
	bool bCreateDirectoryIndex = true;
	bool bFileRegions = false;
	bool bIsUsingChunkAssignment = false;
	bool bIncludeNonAssetFiles = false;
	EAssetRegistryWritebackMethod WriteBackMetadataToAssetRegistry = EAssetRegistryWritebackMethod::Disabled;
	bool bWritePluginSizeSummaryJsons = false; // Only valid if WriteBackMetadataToAssetRegistry != Disabled.

	FOodleDataCompression::ECompressor ShaderOodleCompressor = FOodleDataCompression::ECompressor::Mermaid;
	FOodleDataCompression::ECompressionLevel ShaderOodleLevel = FOodleDataCompression::ECompressionLevel::Normal;

	bool IsDLC() const
	{
		return DLCPluginPath.Len() > 0;
	}
};

// IoChunk per shader group
struct FShaderGroupIoChunk
{
	FIoChunkId ChunkId;
	FIoBuffer CodeIoBuffer;
	uint32 LoadOrderFactor = MAX_uint32; // the smaller the order, the more likely this will be loaded

	static bool Sort(const FShaderGroupIoChunk& A, const FShaderGroupIoChunk& B)
	{
		if (A.LoadOrderFactor == B.LoadOrderFactor)
		{
			// Shader chunk IDs are the hash of the shader so this is consistent across builds.
			return FMemory::Memcmp(A.ChunkId.GetData(), B.ChunkId.GetData(), A.ChunkId.GetSize()) < 0;
		}
		return A.LoadOrderFactor < B.LoadOrderFactor;
	}
};

struct FShaderInfo
{
	enum EShaderType { Normal, Global, Inline };

	FShaderGroupIoChunk ShaderGroupChunk;
	TSet<struct FCookedPackage*> ReferencedByPackages;
	TMap<FContainerTargetSpec*, EShaderType> TypeInContainer;

	// This is used to ensure build determinism and such must be stable across builds.
	static bool Sort(const FShaderInfo* A, const FShaderInfo* B)
	{
		return FShaderGroupIoChunk::Sort(A->ShaderGroupChunk, B->ShaderGroupChunk);
	}
};

struct FCookedPackage
{
	FPackageId GlobalPackageId;
	FName PackageName;
	FName SourcePackageName; // Source package name for redirected package
	TArray<FShaderInfo*> Shaders;
	TArray<FShaderHash> ShaderMapHashes;
	uint64 UAssetSize = 0;
	uint64 OptionalSegmentUAssetSize = 0;
	uint64 UExpSize = 0;
	uint64 TotalBulkDataSize = 0;
	uint64 LoadOrder = MAX_uint64; // Ordered by dependencies
	uint64 DiskLayoutOrder = MAX_uint64; // Final order after considering input order files
	uint64 OverrideDiskLayoutOrder = MAX_uint64; // Final order after applying custom per-container ordering
	FPackageStoreEntryResource PackageStoreEntry;
	int32 PreOrderNumber = -1; // Used for sorting in load order
	bool bPermanentMark = false; // Used for sorting in load order
	bool bIsLocalized = false;
};

struct FLegacyCookedPackage
	: public FCookedPackage
{
	FString FileName;
	FString OptionalSegmentFileName;
	FPackageStorePackage* OptimizedPackage = nullptr;
	FPackageStorePackage* OptimizedOptionalSegmentPackage = nullptr;
};

enum class EContainerChunkType
{
	ShaderCodeLibrary,
	ShaderCode,
	PackageData,
	BulkData,
	OptionalBulkData,
	MemoryMappedBulkData,
	OptionalSegmentPackageData,
	OptionalSegmentBulkData,
	ExternalFile,
	Invalid
};

EContainerChunkType GetContainerChunkTypeFromChunkId(const FIoChunkId& ChunkId);

struct FContainerTargetFile
{
	FContainerTargetSpec*				ContainerTarget = nullptr;
	FCookedPackage*						Package = nullptr;
	FString								NormalizedSourcePath;
	TOptional<FIoBuffer>				SourceBuffer;
	FString								DestinationPath;
	uint64								SourceSize = 0;
	uint64								IdealOrder = 0;
	FIoChunkId							ChunkId;
	/**
	 * Identifies the inputs the chunk is built from, used to look it up in the reference chunk
	 * database and the compression DDC. For a chunk assembled or patched after cooking this is
	 * derived from the pieces it is built out of rather than being the hash of any single one.
	 */
	FIoHash								SourceHash;
	/**
	 * Hash of the payload the chunk will be written from. Only set when the cooked source data is
	 * written through unchanged, otherwise the writer hashes the assembled result once it has it.
	 */
	FIoHash								IoChunkHash;
	FBulkDataCookedIndex				BulkDataCookedIndex;
	TArray<uint8>						PackageHeaderData;
	EContainerChunkType					ChunkType;
	bool								bForceUncompressed = false;
	/** When valid, is source byte identical to provided chunkid, including alignment requirements. */
	FIoChunkId							DuplicateOfChunkId = {};
	TArray<FFileRegion>					FileRegions;
	/** Can contain updated bulkdata properties created during chunk assigner which need to be patched into the final output. */
	TArray<FZenBulkDataLookupTableEntry>	BulkDataLookupTable;
	/** Describes where to read the source data if it is spread out in one or more IoChunks and cannot be found via the ChunkId. */
	TArray<FBulkDataSegment>			BulkDataSegments;
};

struct FPackageRedirectRequest
{
	FPackageId SourcePackageId;
	FPackageId TargetPackageId;
	FName      SourcePackageName;
};

/**
 * Nominal container constituent that has a PackageId but lacks a loadable UPackage body.  These softref-only "packages"
 * enable arbitrary identities (e.g. Verse paths) to participate in the dependency graph without requiring an entire
 * package header per such identity.
 */
struct FRefOnlyPackage
{
	FPackageId Id;
	TArray<FPackageId> SoftPackageReferences;
};

struct FContainerTargetSpec
{
	FIoContainerId ContainerId;
	FIoContainerId OptionalSegmentContainerId;
	FIoContainerHeader Header;
	FIoContainerHeader OptionalSegmentHeader;
	FName Name;
	uint32 ContainerChunkId = MAX_uint32;
	FGuid EncryptionKeyGuid;
	EIoEncryptionMethod EncryptionMethod = EIoEncryptionMethod::AES;
	FString OutputPath;
	FString OptionalSegmentOutputPath;
	TSharedPtr<IIoStoreWriter> IoStoreWriter;
	TSharedPtr<IIoStoreWriter> OptionalSegmentIoStoreWriter;
	TArray<FContainerTargetFile> TargetFiles;
	TArray<TUniquePtr<FIoStoreReader>> PatchSourceReaders;
	EIoContainerFlags ContainerFlags = EIoContainerFlags::None;
	TArray<FCookedPackage*> Packages;
	TArray<FRefOnlyPackage> RefOnlyPackages;
	TSet<FShaderInfo*> GlobalShaders;
	TSet<FShaderInfo*> SharedShaders;
	TSet<FShaderInfo*> UniqueShaders;
	TSet<FShaderInfo*> InlineShaders;
	TArray<FPackageRedirectRequest> PackageRedirects;
	TArray<FPackageRedirectRequest> OptionalSegmentPackageRedirects;
	bool bGenerateDiffPatch = false;
	bool bIsIAD = false;
	// See FContainerChunk::IADShaderRedirectContainer.
	FString IADShaderRedirectContainer;
};

/**
 * Finds where the extension starts in a path.
 *
 * We can't just find the left most '.' in the file name because the path might
 * contain a bulkdata cooked index (@see FBulkDataCookedIndex) and we don't want
 * to include the index part. We are attempting to match up the extensions with
 * those found in the constructor of FCookedFileStatMap.
 *
 * For example take the following filenames and the extensions we want to find:
 * <packagename>.m.ubulk   -> .m.ubulk
 * <packagename>.o.ubulk   -> .o.ubulk
 * <packagename>.001.ubulk ->.ubulk
 *
 * So we want to find the left most '.' unless that is followed by only numeric
 * values in which case we have found a cooked index and we want to find the '.'
 * after those values.
 */
int32 GetFullExtensionStartIndex(FStringView Path);

FStringView GetFullExtension(FStringView Path);

using FPackageIdMap = TMap<FPackageId, FCookedPackage*>;
	
/** Creates middleware for one container build, from each registered IIoStoreMiddlewareFactory. */
TArray<TUniquePtr<IIoStoreMiddleware>> CreateIoStoreMiddlewares();

/** The inline oplog fields the build's middlewares want. */
TArray<FUtf8String> GatherMiddlewareOplogAttachmentKeys(const FIoStoreArguments& Arguments);

/** The non-package oplog ops the build's middlewares want. */
TArray<FUtf8String> GatherMiddlewareOplogOpKeys(const FIoStoreArguments& Arguments);

/** Gives each of the build's middlewares a chance to change each container. */
void PostprocessWithModularFeatures(
	const FIoStoreArguments& Arguments,
	const FPackageIdMap& PackageIdMap,
	TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets);

} // namespace UE::IoStore::Private

