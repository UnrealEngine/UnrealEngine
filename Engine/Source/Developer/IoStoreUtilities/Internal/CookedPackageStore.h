// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "IO/IoBuffer.h"
#include "IO/IoChunkId.h"
#include "IO/IoHash.h"
#include "IO/IoStatus.h"
#include "IoStoreChunkAssignment.h"
#include "Misc/Optional.h"
#include "Serialization/PackageStore.h"
#include "Serialization/FileRegions.h"
#include "Tasks/Task.h"
#include "UObject/NameTypes.h"

namespace UE { class FZenStoreHttpClient; }
namespace UE::IoStore::Private { struct FCookedPackage; }

class FCookedPackageStore
{
public:
	struct FChunkInfo
	{
		FIoChunkId ChunkId;
		FIoHash ChunkHash;
		uint64 ChunkSize = 0;
		FName PackageName;
		FString RelativeFileName;
		TArray<FFileRegion> FileRegions;
	};

	IOSTOREUTILITIES_API FCookedPackageStore(FStringView InCookedDir);

	FIoStatus LoadManifest(const TCHAR* ManifestFilename);
	IOSTOREUTILITIES_API FIoStatus LoadProjectStore(const TCHAR* ProjectStoreFilename);

	IOSTOREUTILITIES_API FIoChunkId GetChunkIdFromFileName(const FString& Filename) const;
	IOSTOREUTILITIES_API const FChunkInfo* GetChunkInfoFromChunkId(const FIoChunkId& ChunkId) const;
	IOSTOREUTILITIES_API const FChunkInfo* GetChunkInfoFromFileName(const FString& Filename) const;
	IOSTOREUTILITIES_API FString GetRelativeFilenameFromChunkId(const FIoChunkId& ChunkId) const;
	IOSTOREUTILITIES_API FName GetPackageNameFromChunkId(const FIoChunkId& ChunkId) const;
	IOSTOREUTILITIES_API FName GetPackageNameFromFileName(const FString& Filename) const;
	IOSTOREUTILITIES_API const FPackageStoreEntryResource* GetPackageStoreEntry(FPackageId PackageId) const;
	IOSTOREUTILITIES_API void TrimReferencesOfUncooked(const TArray<UE::IoStore::Private::FCookedPackage*>& Packages) const;

	IOSTOREUTILITIES_API bool HasZenStoreClient() const;
	IOSTOREUTILITIES_API UE::FZenStoreHttpClient* GetZenStoreClient();

	IOSTOREUTILITIES_API TIoStatusOr<FIoBuffer> ReadChunk(const FIoChunkId& ChunkId);
	IOSTOREUTILITIES_API UE::Tasks::FTask ReadChunkAsync(const FIoChunkId& ChunkId, TFunction<void(TIoStatusOr<FIoBuffer>)>&& Callback);

	// Returns the ChunkAssignment loaded out of the same oplog that populated the package
	// store, or nullptr if the oplog did not carry one. Populated as a side-effect of
	// LoadProjectStore / LoadManifest — no second HTTP fetch.
	IOSTOREUTILITIES_API bool HasChunkAssignment() const;
	IOSTOREUTILITIES_API const UE::IoStore::Private::FChunkAssignment* GetChunkAssignment() const;

	/**
	 * Returns the cook's Metadata folder (defined as a folder named Metadata under CookedDir that has the expected
	 * filelist from the cooker) or empty if not found. Searches the CookedDir on first call and caches the result.
	 */
	IOSTOREUTILITIES_API const FString& GetMetadataFilesDir();

private:
	void ParseOplog(FCbObject& OplogObject);
	FIoStatus LoadChunkHashes();
	void TryLoadChunkAssignment(const FCbObject& OplogObject);
	void TryLoadReferencesOfUncooked(const FCbObject& OplogObject);
	void TryLoadReferencesOfUncookedFromMetadataFile();
	void LoadReferencesOfUncooked(FCbObjectView Op);

	TUniquePtr<UE::FZenStoreHttpClient> ZenStoreClient;
	FString CookedDir;
	FString MetadataFilesDir;
	TMap<FPackageId, FPackageStoreEntryResource> PackageIdToEntry;
	TMap<FString, FIoChunkId> FilenameToChunkIdMap;
	TMap<FIoChunkId, FChunkInfo> ChunkInfoMap;
	TMap<FPackageId, TSet<FPackageId>> ReferencesOfUncooked;
	TOptional<UE::IoStore::Private::FChunkAssignment> ChunkAssignment;
};
