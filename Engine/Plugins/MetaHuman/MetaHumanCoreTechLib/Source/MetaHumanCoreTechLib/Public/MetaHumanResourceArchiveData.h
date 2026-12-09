// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Engine/DataAsset.h"
#include "HAL/CriticalSection.h"
#include "Serialization/BulkData.h"
#include "Templates/SharedPointer.h"

#include "MetaHumanResourceArchiveData.generated.h"

#define UE_API METAHUMANCORETECHLIB_API

class IMetaHumanResourceArchive;

namespace UE::MetaHuman::Private
{
	class FBulkDataResourceArchive;
}

/** One file packed into a UMetaHumanResourceArchiveData payload. */
USTRUCT()
struct FMetaHumanResourceArchiveEntry
{
	GENERATED_BODY()

	/** Archive-relative path with '/' separators. */
	UPROPERTY(VisibleAnywhere, Category = "Resource Archive")
	FString Path;

	/** Byte offset of the file in the payload. */
	UPROPERTY()
	int64 Offset = 0;

	/** Size of the file in bytes. */
	UPROPERTY(VisibleAnywhere, Category = "Resource Archive")
	int64 Size = 0;
};

/**
 * A directory of model files packed into one asset, so the whole directory cooks as a single payload.
 * Filled in the editor from the loose files the pipeline delivers; at runtime files are read on demand by byte
 * range. Mount CreateArchive() with IMetaHumanCoreTechLib::MountResourceArchive.
 */
UCLASS(MinimalAPI)
class UMetaHumanResourceArchiveData : public UDataAsset
{
	GENERATED_BODY()

public:

	/**
	 * Returns an archive over the current contents. The archive keeps this asset alive until it is released.
	 * It snapshots the file table, so it is only valid until the contents change: clearing or re-ingesting while an
	 * archive is mounted is unsupported, and its reads return wrong data or fail until it is remounted.
	 */
	UE_API TSharedRef<IMetaHumanResourceArchive> CreateArchive() const;

	UE_API virtual void Serialize(FArchive& Ar) override;

#if WITH_EDITOR
	/** Removes all ingested files. Archives created earlier become invalid (see CreateArchive). */
	UFUNCTION(CallInEditor, Category = "Resource Archive")
	UE_API void ClearContents();

	/** Asks for a directory and replaces the contents with every file under it. */
	UFUNCTION(CallInEditor, Category = "Resource Archive", meta = (DisplayName = "Ingest Directory..."))
	void PickAndIngestDirectory();

	/**
	 * Replaces the contents with every file under InDirectory, a file system path. Archives created earlier become
	 * invalid (see CreateArchive).
	 * Returns false (and logs) on failure: unchanged if a file cannot be opened, emptied if a read fails midway.
	 */
	UE_API bool IngestDirectory(const FString& InDirectory);

	/** Asks for a directory and writes every archived file into it. */
	UFUNCTION(CallInEditor, Category = "Resource Archive", meta = (DisplayName = "Unpack To Directory..."))
	void PickAndUnpackToDirectory() const;

	/**
	 * Writes every archived file under InDirectory, a file system path, recreating the archived subdirectories and
	 * overwriting existing files. Returns false (and logs) at the first file that fails.
	 */
	UE_API bool UnpackToDirectory(const FString& InDirectory) const;
#endif

private:

	friend class UE::MetaHuman::Private::FBulkDataResourceArchive;

	/** Fills OutData with the payload bytes starting at InOffset. */
	bool ReadPayloadRange(int64 InOffset, TArrayView64<uint8> OutData) const;

	UPROPERTY(VisibleAnywhere, Category = "Resource Archive")
	TArray<FMetaHumanResourceArchiveEntry> Entries;

	/** Every file back to back, stored uncompressed so a file can be read without reading the rest. */
	FByteBulkData Payload;

	/** FByteBulkData does not support concurrent access, so every payload read, save and ingest takes this. */
	mutable FCriticalSection PayloadLock;
};

#undef UE_API
