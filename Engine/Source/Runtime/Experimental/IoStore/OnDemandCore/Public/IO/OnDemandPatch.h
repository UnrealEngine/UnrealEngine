// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "IO/IoHash.h"
#include "IO/IoStatus.h"
#include "Misc/AES.h"
#include "Misc/Guid.h"
#include "Misc/IEngineCrypto.h"

#define UE_API IOSTOREONDEMANDCORE_API

namespace UE::IoStore
{

/** Holds the result of patching an on-demand container TOC. */
struct FOnDemandTocPatchResult
{
	/** Number of chunk(s) before patching. */
	int32 OriginalChunkCount = 0;
	/** Number of chunk(s) remaining after patching. */
	int32 PatchedChunkCount = 0;
	uint64 OriginalEncodedBytes = 0;
	/** Total encoded size of the removed chunk(s). */
	uint64 RemovedEncodedBytes = 0;
	/** Number of chunk(s) marked as deleted in the patched container TOC(s). */
	int32 DeletedChunkCount = 0;
};

/** Options for patching an on-demand container TOC. */
struct FOnDemandTocPatchOptions
{
	/** Key used to sign the patched container TOC, required when the container is signed unless signing is skipped. */
	FRSAKeyHandle SigningKey = InvalidRSAKeyHandle;
	/** Write the patched container TOC unsigned, even if the container is signed. */
	bool bSkipSigning = false;
	/** Move the original on-demand container TOC to a file next to it with the extension .ubackup, otherwise the original is left unchanged. */
	bool bKeepBackup = false;
	FString PatchInfoPath;
	/** Keys by GUID, required when the container TOC has encrypted sections (chunk IDs). */
	TMap<FGuid, FAES::FAESKey> DecryptionKeys;
};

struct FOnDemandPatchPaths
{
	FString InputPath;
	FString OutputPath;
};

/** An on-demand container TOC to patch and the container TOC(s) to patch it against. */
struct FOnDemandTocPatchInput
{
	FOnDemandPatchPaths OnDemandToc;
	TArray<FOnDemandPatchPaths> UTocs;
};

/**
 * Describes a completed patch, written last by PatchOnDemandContainerTocs when PatchInfoPath is set.
 * Records the hash of every file the patch depends on: the patched and backup on-demand container TOC(s),
 * the built-in container TOC(s) and the deletion-only patch container TOC(s). Verify checks that the files
 * on disk still match before the patch is mounted, so an interrupted patch or a change to any of the files,
 * e.g. a game update of the built-in content, invalidates the patch.
 * The hashes are not keyed, this detects stale or incomplete patches but is not a protection against tampering.
 */
struct FOnDemandPatchInfo
{
	struct FOnDemandTocEntry
	{
		FString RelPath;
		FIoHash PatchedHash;
		FIoHash BackupHash;
	};

	struct FFileEntry
	{
		FString Name;
		FIoHash Hash;
	};

	UE_API static TIoStatusOr<FOnDemandPatchInfo>	Load(const FString& PatchInfoPath);
	UE_API FIoStatus								Save(const FString& PatchInfoPath) const;
	UE_API FIoStatus								Verify(const FString& PatchInfoPath, TConstArrayView<FOnDemandTocPatchInput> Inputs) const;

	TArray<FOnDemandTocEntry>	OnDemandTocs;
	TArray<FFileEntry>			PatchedUTocs;
	TArray<FFileEntry>			BuiltInUTocs;
};

/**
 * Patch on-demand container TOC(s) by removing all chunk(s) already present in the container(s) each TOC is patched
 * against, and write a patched container TOC for each container where every chunk remaining in any of the on-demand
 * container TOC(s) is marked as deleted. A chunk is present if a container has the same chunk ID with the same encoded
 * hash. Every container in each on-demand container TOC is patched. A container shared by several on-demand container
 * TOCs gets a single patched container TOC, which is only written when there are chunk(s) to mark as deleted.
 * @param	Inputs	The on-demand container TOC(s) to patch.
 * @param	Options	Signing and backup options.
 * @return			One result for each input.
 */
UE_API TIoStatusOr<TArray<FOnDemandTocPatchResult>> PatchOnDemandContainerTocs(
	TConstArrayView<FOnDemandTocPatchInput> Inputs,
	const FOnDemandTocPatchOptions& Options = FOnDemandTocPatchOptions());

/**
 * Verify a patched on-demand container TOC against the backup of the original TOC, by making sure that every partition
 * hash of every container in the patched TOC exists in the same container of the backup TOC.
 * @param	OnDemandTocPath			Path to the patched on-demand container TOC (.uondemandtoc).
 * @param	OnDemandBackupTocPath	Path to the backup of the original on-demand container TOC (.ubackup).
 */
UE_API FIoStatus VerifyPatchedOnDemandContainerToc(const TCHAR* OnDemandTocPath, const TCHAR* OnDemandBackupTocPath);

} // namespace UE::IoStore

#undef UE_API
