// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoStatus.h"
#include "Misc/IEngineCrypto.h"

#define UE_API IOSTOREONDEMANDCORE_API

namespace UE::IoStore
{

/** Holds the result of patching an on-demand container TOC. */
struct FOnDemandTocPatchResult
{
	/** Number of chunk(s) before patching. */
	int32 ChunkCount = 0;
	/** Number of chunk(s) removed. */
	int32 RemovedChunkCount = 0;
	/** Number of chunk(s) remaining after patching. */
	int32 RemainingChunkCount = 0;
	/** Total encoded size of the removed chunk(s). */
	uint64 RemovedEncodedBytes = 0;
	/** Number of chunk(s) marked as deleted in the patched container TOC. */
	int32 DeletedChunkCount = 0;
};

/** Options for patching an on-demand container TOC. */
struct FOnDemandTocPatchOptions
{
	/** Key used to sign the patched container TOC, required when the container is signed unless signing is skipped. */
	FRSAKeyHandle SigningKey = InvalidRSAKeyHandle;
	/** Write the patched container TOC unsigned, even if the container is signed. */
	bool bSkipSigning = false;
	/** Keep the original on-demand container TOC next to the patched one, with the extension .ubackup. */
	bool bKeepBackup = false;
	/** Also write an empty container file (.ucas) next to the patched container TOC. */
	bool bWriteEmptyContainerFile = true;
};

/**
 * Patch an on-demand container TOC by removing all chunk(s) already present in a container, and write a patched
 * container TOC where every chunk remaining in the on-demand container TOC is marked as deleted. A chunk is present
 * if the container has the same chunk ID with the same encoded hash. Only the on-demand container with the same
 * container ID as the container is patched, any other container(s) are kept unchanged.
 * @param	OnDemandTocPath	Path to the on-demand container TOC (.uondemandtoc), overwritten with the patched TOC.
 * @param	UTocPath		Path to the container TOC (.utoc) holding the chunk(s) to remove.
 * @param	PatchedUTocPath	Path to write the patched container TOC (.utoc) to.
 * @param	Options			Signing and backup options.
 */
UE_API TIoStatusOr<FOnDemandTocPatchResult> PatchOnDemandContainerToc(
	const TCHAR* OnDemandTocPath,
	const TCHAR* UTocPath,
	const TCHAR* PatchedUTocPath,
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
