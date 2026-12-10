// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "IO/IoChunkId.h"
#include "IO/IoStatus.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/CompactBinary.h"
#include "UObject/NameTypes.h"

namespace UE { class FZenStoreHttpClient; }

namespace UE::IoStore::Private
{

/**
 * Oplog key of the op the post-cook chunk assigner appends. An op under this key whose value is not an attachment means
 * "no assignment"; the cook appends one at the start of an incremental session so that an assignment inherited from a
 * previous cook is never honoured by staging and IoStore.
 */
inline constexpr FUtf8StringView ChunkAssignmentOplogKey = UTF8TEXTVIEW("ChunkAssignment");

struct FBulkDataSegment
{
	FIoChunkId	ChunkId{};
	uint64		Offset = 0;
	uint64		Size = 0;
};

struct FContainerChunkFile
{
	FIoChunkId					ChunkId{};
	FString						PackageName;
	FString						FilePath;
	FString						UfsPath;
	uint64						Size = 0;
	bool						bCompress = true;
	bool						bEncrypt = false;
	bool						bRehydrate = false;
	TArray<FZenBulkDataLookupTableEntry>	BulkDataLookupTable;
	TArray<FBulkDataSegment>	BulkDataSegments;
};

struct FContainerChunk
{
	uint32	ContainerChunkId = MAX_uint32;
	FString Name;
	FString EncryptionKeyGuid;
	FString EncryptionMethod;
	FString Path;
	bool	bOnDemand = false;
	bool	bIsIAD = false;
	// Installed container that receives this IAD container's shader code. On platforms listed in
	// [ShaderCodeLibrary.PakChunkOverride]:IADShaderAssignmentDisabledPlatforms all of it moves there, or to
	// PrimaryContainerForIADShaderCodeRedirect when empty. Elsewhere only the shadermaps a resident child of that
	// container also uses move there and the rest stay on demand; when empty everything stays on demand.
	FString IADShaderRedirectContainer;
	bool	bSigned = false;
	bool	bEncryptIndex = false;
	// Container-level compression decision resolved by the chunk assigner. Defaults off; the op
	// carries an explicit "compressed" flag for containers that opt in.
	bool	bCompress = false;
	TArray<FContainerChunkFile> Files;
};

struct FChunkAssignment
{
	TArray<FContainerChunk> Containers;

	/**
	 * Convert the structured FChunkAssignment(centralized oplog reader, see FromOplog)
	 * into the chunk-name -> package-names shape that the commandlet's downstream steps
	 * (AR rewrite, localization chunking) already consume.
	 */
	IOSTOREUTILITIES_API TMap<FString, TArray<FName>> ToChunkPackageMap() const;

	/**
	 * Read a ChunkAssignment payload from a Zen oplog. Each file entry is self-describing
	 * (id / pkg / ufs / path)
	 *
	 * Fetches the ChunkAssignment op by key, not the whole oplog, then reads its attachment.
	 * Used by standalone tools (e.g. ChunkAssignerCommandlet) that only have a ProjectId /
	 * OplogId in scope and no FCookedPackageStore.
	 *
	 * This is the centralized reader of a chunk assignment op
	 * produced by AutomationScripts.Oplog.ChunkAssignmentJsonWriter::WriteOp.
	 */
	static IOSTOREUTILITIES_API TIoStatusOr<FChunkAssignment> FromOplog(const FString& ProjectId, const FString& OplogId);

	/**
	 * As FromOplog(ProjectId, OplogId), but through ZenStoreClient, which is opened read-only on the oplog here. For a
	 * cook stored on a zenserver other than the default service instance (see UE::FZenProjectStoreInfo).
	 */
	static IOSTOREUTILITIES_API TIoStatusOr<FChunkAssignment> FromOplog(UE::FZenStoreHttpClient& ZenStoreClient, const FString& ProjectId, const FString& OplogId);

	/**
	 * Parse a ChunkAssignment op out of an already-fetched oplog. Used by FCookedPackageStore,
	 * which has already done GetOplog().Get() and built ZenStoreClient as part of
	 * LoadProjectStore / LoadManifest — no second HTTP fetch happens here.
	 *
	 * Finds the "ChunkAssignment" key, ReadChunks the attachment via ZenClient, and delegates
	 * to FromCbObject. Returns EIoErrorCode::NotFound when the op is absent (an expected case
	 * for oplogs that don't carry a chunk assignment).
	 */
	static IOSTOREUTILITIES_API TIoStatusOr<FChunkAssignment> ParseFromOplog(const FCbObject& OplogObject, UE::FZenStoreHttpClient& ZenClient);

	/**
	 * Pure compact-binary parser. Both FromOplog and ParseFromOplog funnel through here.
	 * Each file entry carries its own id / pkg / ufs / path,
	 */
	static IOSTOREUTILITIES_API bool FromCbObject(const FCbObject& AssignmentOp, FChunkAssignment& OutAssignment);
};

} // namespace UE::IoStore::Private
