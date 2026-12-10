// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/OnDemandPatch.h"

#include "Algo/AllOf.h"
#include "HAL/FileManager.h"
#include "IO/IoStore.h"
#include "IO/IoStoreOnDemand.h"
#include "IO/PackageId.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryValidation.h"
#include "Serialization/CompactBinaryWriter.h"

#ifndef WITH_IOSTORE_ONDEMAND_TESTS
#define WITH_IOSTORE_ONDEMAND_TESTS 0
#endif

#if WITH_IOSTORE_ONDEMAND_TESTS
#include "Misc/ScopedTemporaryDirectory.h"
#include "TestHarness.h"
#endif

namespace UE::IoStore
{

static FString GetOnDemandBackupTocPath(const FString& OnDemandTocPath)
{
	return FPaths::ChangeExtension(OnDemandTocPath, TEXT(".ubackup"));
}

// Hashes the whole file. Returns FIoHash::Zero if the file can't be opened or read, which is never a valid hash
// in the patch info and therefore always mismatches.
static FIoHash HashFile(const TCHAR* Filename)
{
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(Filename));
	if (Reader.IsValid() == false)
	{
		return FIoHash::Zero;
	}

	FIoHashBuilder HashBuilder;
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(64 * 1024);
	for (int64 Remaining = Reader->TotalSize(); Remaining > 0;)
	{
		const int64 ChunkSize = FMath::Min<int64>(Remaining, Buffer.Num());
		Reader->Serialize(Buffer.GetData(), ChunkSize);
		if (Reader->IsError())
		{
			return FIoHash::Zero;
		}
		HashBuilder.Update(Buffer.GetData(), ChunkSize);
		Remaining -= ChunkSize;
	}

	return HashBuilder.Finalize();
}

// Returns the package ID of a chunk that belongs to a package, i.e. its package data or bulk data.
static bool TryGetPackageId(const FIoChunkId& ChunkId, FPackageId& OutPackageId)
{
	switch (ChunkId.GetChunkType())
	{
	case EIoChunkType::ExportBundleData:
	case EIoChunkType::BulkData:
	case EIoChunkType::OptionalBulkData:
	case EIoChunkType::MemoryMappedBulkData:
		break;
	default:
		return false;
	}

	uint64 PackageIdValue = 0;
	FMemory::Memcpy(&PackageIdValue, ChunkId.GetData(), sizeof(PackageIdValue));
	OutPackageId = FPackageId::FromValue(PackageIdValue);
	return true;
}

static FIoStatus HashFileChecked(const FString& Path, FIoHash& OutHash)
{
	OutHash = HashFile(*Path);
	if (OutHash.IsZero())
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError) << TEXT("Failed to hash '") << *Path << TEXT("'");
	}
	return FIoStatus::Ok;
}

////////////////////////////////////////////////////////////////////////////////
// The unique set of built-in container TOCs referenced by all inputs. Several on-demand TOCs can be patched against
// the same built-in container (e.g. plugin.uondemandtoc and pluginondemand.uondemandtoc both against the base
// container). Each built-in container gets a single patch container that collects the deletions from all inputs.
// ContainerIndicesByInput maps each input to the indices of its built-in containers in UTocPaths/PatchedUTocPaths.
struct FOnDemandTocPatchContainers
{
	TArray<FString>			UTocPaths;
	TArray<FString>			PatchedUTocPaths;
	TArray<TArray<int32>>	ContainerIndicesByInput;
};

static TIoStatusOr<FOnDemandTocPatchContainers> GetPatchContainers(TConstArrayView<FOnDemandTocPatchInput> Inputs)
{
	if (Inputs.IsEmpty())
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Expected at least one on-demand container TOC to patch"));
	}

	FOnDemandTocPatchContainers Containers;
	Containers.ContainerIndicesByInput.SetNum(Inputs.Num());
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const FOnDemandTocPatchInput& Input = Inputs[InputIndex];
		if (FPaths::IsSamePath(Input.OnDemandToc.InputPath, Input.OnDemandToc.OutputPath))
		{
			return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Expected the patched on-demand container TOC path to differ from the on-demand container TOC path"));
		}

		if (Input.UTocs.IsEmpty())
		{
			return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Expected at least one container TOC to patch against"));
		}

		// Merge built-in containers shared between inputs. A shared container must map to the same patched container
		// path, otherwise its deletions would be split across two patch containers.
		for (const FOnDemandPatchPaths& UToc : Input.UTocs)
		{
			if (FPaths::IsSamePath(UToc.InputPath, UToc.OutputPath))
			{
				return FIoStatusBuilder(EIoErrorCode::InvalidParameter)
					<< TEXT("Expected the patched container TOC path to differ from '") << UToc.InputPath << TEXT("'");
			}

			int32 ContainerIndex = Containers.UTocPaths.IndexOfByPredicate([&UToc](const FString& UTocPath) { return FPaths::IsSamePath(UTocPath, UToc.InputPath); });
			if (ContainerIndex == INDEX_NONE)
			{
				ContainerIndex = Containers.UTocPaths.Add(UToc.InputPath);
				Containers.PatchedUTocPaths.Add(UToc.OutputPath);
			}
			else if (!FPaths::IsSamePath(Containers.PatchedUTocPaths[ContainerIndex], UToc.OutputPath))
			{
				return FIoStatusBuilder(EIoErrorCode::InvalidParameter)
					<< TEXT("Expected a single patched container TOC path for '") << UToc.InputPath << TEXT("'");
			}
			Containers.ContainerIndicesByInput[InputIndex].AddUnique(ContainerIndex);
		}
	}

	return Containers;
}

TIoStatusOr<TArray<FOnDemandTocPatchResult>> PatchOnDemandContainerTocs(
	TConstArrayView<FOnDemandTocPatchInput> Inputs,
	const FOnDemandTocPatchOptions& Options)
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V2;

	TRACE_CPUPROFILER_EVENT_SCOPE(PatchOnDemandContainerTocs);

	// Step 1: Validate the options and inputs. The patch info records the hash of the backup TOC(s), so it can only
	// be written when the original on-demand TOC(s) are kept as a backup.
	const bool bWritePatchInfo = !Options.PatchInfoPath.IsEmpty();
	if (bWritePatchInfo && !Options.bKeepBackup)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Expected a backup of the on-demand container TOC(s) when writing a patch info"));
	}

	TIoStatusOr<FOnDemandTocPatchContainers> MaybeContainers = GetPatchContainers(Inputs);
	if (!MaybeContainers.IsOk())
	{
		return MaybeContainers.Status();
	}
	const FOnDemandTocPatchContainers	Containers				= MaybeContainers.ConsumeValueOrDie();
	const TArray<FString>&				UTocPaths				= Containers.UTocPaths;
	const TArray<FString>&				PatchedUTocPaths		= Containers.PatchedUTocPaths;
	const TArray<TArray<int32>>&		ContainerIndicesByInput	= Containers.ContainerIndicesByInput;

	// Step 2: Delete any existing patch info before touching other files. The patch info is written last and marks
	// the patch as complete, so if patching fails or is interrupted from here on there is no patch info and the
	// caller detects the leftover files as a stale patch and rolls it back.
	if (bWritePatchInfo && !IFileManager::Get().Delete(*Options.PatchInfoPath, false, true, true) && IFileManager::Get().FileExists(*Options.PatchInfoPath))
	{
		return FIoStatusBuilder(EIoErrorCode::WriteError) << TEXT("Failed to delete '") << Options.PatchInfoPath << TEXT("'");
	}

	// Step 3: Read every built-in container TOC once and hash its chunks. The hashes decide which on-demand chunks
	// are unchanged, and the TOCs are used to write the patch containers in step 5.
	TArray<TMap<FIoChunkId, FIoHash>>	ExistingHashesByContainer;
	TArray<FIoStoreTocResource>			ExistingTocs;
	TArray<TSet<FIoChunkId>>			ChunkIdsToMarkAsDeletedByContainer;
	ExistingHashesByContainer.Reserve(UTocPaths.Num());
	ExistingTocs.Reserve(UTocPaths.Num());
	ChunkIdsToMarkAsDeletedByContainer.SetNum(UTocPaths.Num());
	for (const FString& UTocPath : UTocPaths)
	{
		TIoStatusOr<FHashContainerChunksResult> HashResult = HashIoContainerChunks(*UTocPath, Options.DecryptionKeys);

		if (!HashResult.IsOk())
		{
			return HashResult.Status();
		}

		ExistingHashesByContainer.Add(HashResult.ConsumeValueOrDie().HashByChunkId);

		FIoStoreTocResource& ExistingToc = ExistingTocs.AddDefaulted_GetRef();
		FIoStatus Status = FIoStoreTocResource::Read(*UTocPath, EIoStoreTocReadOptions::ReadAll, ExistingToc);

		if (!Status.IsOk())
		{
			return Status;
		}

		// Step 5 copies chunk IDs and chunk meta data from this TOC, so they must be plaintext
		if (EnumHasAnyFlags(ExistingToc.Header.ContainerFlags, EIoContainerFlags::Encrypted))
		{
			if (const FAES::FAESKey* Key = Options.DecryptionKeys.Find(ExistingToc.Header.EncryptionKeyGuid))
			{
				FIoStatus DecryptStatus = ExistingToc.DecryptSections(*Key);

				if (!DecryptStatus.IsOk())
				{
					return DecryptStatus;
				}
			}
			else if (ExistingToc.Header.HasEncryptedTocSections())
			{
				return FIoStatusBuilder(EIoErrorCode::InvalidEncryptionKey)
					<< TEXT("Missing decryption key for the encrypted chunk IDs in '") << UTocPath << TEXT("'");
			}
		}
	}

	// Step 4: Patch each on-demand TOC against its built-in containers. For every chunk:
	// * Unchanged, the chunk exists in at least one of the input's built-in containers and the hash matches in all
	//   of them. It is removed from the patched on-demand TOC and is read from the built-in container instead.
	// * Changed or new, the chunk is kept in the patched on-demand TOC. If a built-in container has a copy, that copy
	//   is stale and the chunk is marked as deleted in that container so the patched on-demand chunk is used.
	// * Exception, the unchanged package data chunk of a package with changed chunks (e.g. changed bulk data) is kept
	//   but not marked as deleted, so the package resolves to the patched container and its changed chunks are installed.
	// Deletions are collected per built-in container across all inputs.
	TArray<FOnDemandTocPatchResult> Results;
	TArray<FOnDemandTocPatchWriter> Writers;
	Results.SetNum(Inputs.Num());
	Writers.SetNum(Inputs.Num());
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const FOnDemandTocPatchInput&	Input				= Inputs[InputIndex];
		const TArray<int32>&			ContainerIndices	= ContainerIndicesByInput[InputIndex];
		FOnDemandTocPatchResult&		Result				= Results[InputIndex];
		FOnDemandTocPatchWriter&		Writer				= Writers[InputIndex];

		TIoStatusOr<FOnDemandTocReader> ReaderResult = FOnDemandTocReader::Read(Input.OnDemandToc.InputPath);
		if (!ReaderResult.IsOk())
		{
			return ReaderResult.Status();
		}
		const FOnDemandTocReader Reader = ReaderResult.ConsumeValueOrDie();

		if (Reader.Containers().IsEmpty())
		{
			return FIoStatusBuilder(EIoErrorCode::NotFound) << TEXT("No container(s) in '") << Input.OnDemandToc.InputPath << TEXT("'");
		}

		auto IsUnchangedChunk = [&ContainerIndices, &ExistingHashesByContainer](const FIoChunkId& ChunkId, const FOnDemandChunkEntry& ChunkEntry)
		{
			bool bIsExistingChunk = false;
			bool bIsUnchangedChunk = true;
			for (const int32 ContainerIndex : ContainerIndices)
			{
				if (const FIoHash* ExistingHash = ExistingHashesByContainer[ContainerIndex].Find(ChunkId))
				{
					bIsExistingChunk = true;
					bIsUnchangedChunk &= FOnDemandChunkHash::From(*ExistingHash) == ChunkEntry.Hash;
				}
			}
			return bIsExistingChunk && bIsUnchangedChunk;
		};

		// Collect the packages with at least one changed or new chunk, e.g. changed bulk data with unchanged package
		// data. Packages are resolved for install through their package data chunk, so it must stay in the patched
		// on-demand TOC for the changed bulk data to be installed, see below.
		TSet<FPackageId> PackageIdsWithChangedChunks;
		for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
		{
			FOnDemandTocStorage Storage;
			TIoStatusOr<FOnDemandContainerTocView> ViewResult = Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None);
			if (!ViewResult.IsOk())
			{
				return ViewResult.Status();
			}
			const FOnDemandContainerTocView ContainerToc = ViewResult.ConsumeValueOrDie();

			for (int32 Index = 0; Index < ContainerToc.ChunkIds.Num(); ++Index)
			{
				FPackageId PackageId;
				if (TryGetPackageId(ContainerToc.ChunkIds[Index], PackageId) && !IsUnchangedChunk(ContainerToc.ChunkIds[Index], ContainerToc.ChunkEntries[Index]))
				{
					PackageIdsWithChangedChunks.Add(PackageId);
				}
			}
		}

		Writer.Begin(Reader);
		for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
		{
			FOnDemandTocStorage Storage;
			TIoStatusOr<FOnDemandContainerTocView> ViewResult = Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::ReadAttachedChunks);
			if (!ViewResult.IsOk())
			{
				return ViewResult.Status();
			}
			const FOnDemandContainerTocView ContainerToc = ViewResult.ConsumeValueOrDie();

			Writer.BeginContainer(ContainerEntry, ContainerToc);
			for (int32 Index = 0; Index < ContainerToc.ChunkIds.Num(); ++Index)
			{
				const FIoChunkId&			ChunkId = ContainerToc.ChunkIds[Index];
				const FOnDemandChunkEntry&	ChunkEntry = ContainerToc.ChunkEntries[Index];
				++Result.OriginalChunkCount;
				Result.OriginalEncodedBytes += ChunkEntry.EncodedSize;

				// An unchanged package data chunk is kept when the package has changed chunks. Otherwise the package
				// would be marked as deleted in the patched container header and resolve to the built-in package, and
				// its changed bulk data would never be installed. The built-in copy is identical and stays visible.
				const bool bIsUnchangedChunk = IsUnchangedChunk(ChunkId, ChunkEntry);
				FPackageId PackageId;
				const bool bIsRequiredPackageData = bIsUnchangedChunk
					&& ChunkId.GetChunkType() == EIoChunkType::ExportBundleData
					&& TryGetPackageId(ChunkId, PackageId)
					&& PackageIdsWithChangedChunks.Contains(PackageId);

				if (bIsUnchangedChunk && !bIsRequiredPackageData)
				{
					Result.RemovedEncodedBytes += ChunkEntry.EncodedSize;
					continue;
				}

				// The chunk is changed, new or required package data. Keep it, including its compression blocks, in the
				// patched on-demand TOC.
				TConstArrayView<uint32>			BlockSizes;
				TConstArrayView<FIoBlockHash>	BlockHashes;
				if (const uint32 BlockOffset = ChunkEntry.BlockInfo.Offset(); BlockOffset != ~uint32(0))
				{
					const uint32 BlockCount = ChunkEntry.BlockInfo.Count();
					if (uint64(BlockOffset) + BlockCount > uint64(ContainerToc.BlockSizes.Num()))
					{
						return FIoStatusBuilder(EIoErrorCode::CorruptToc)
							<< TEXT("Invalid block range for chunk '") << LexToString(ChunkId)
							<< TEXT("' in '") << Input.OnDemandToc.InputPath << TEXT("'");
					}

					BlockSizes	= ContainerToc.BlockSizes.Slice(BlockOffset, BlockCount);
					BlockHashes	= ContainerToc.BlockHashes.Slice(BlockOffset, BlockCount);
				}

				Writer.AddChunkEntry(ChunkId, ChunkEntry, BlockSizes, BlockHashes);
				// Hide the stale built-in copy of a changed chunk in every built-in container that has one.
				for (const int32 ContainerIndex : ContainerIndices)
				{
					if (!bIsUnchangedChunk && ExistingHashesByContainer[ContainerIndex].Contains(ChunkId))
					{
						bool bIsAlreadyMarked = false;
						ChunkIdsToMarkAsDeletedByContainer[ContainerIndex].Add(ChunkId, &bIsAlreadyMarked);
						if (!bIsAlreadyMarked)
						{
							++Result.DeletedChunkCount;
						}
					}
				}
				++Result.PatchedChunkCount;
			}

			// Attached chunks of removed chunk entries are dropped by the writer
			for (const FOnDemandAttachedChunkEntry& AttachedChunk : ContainerToc.AttachedChunkEntries)
			{
				Writer.AddAttachedChunk(AttachedChunk.ChunkId, ContainerToc.AttachedChunks.Mid(AttachedChunk.Offset, AttachedChunk.Size));
			}
			Writer.EndContainer();
		}
	}

	// Step 5: Write one deletion-only patch container per built-in container. It has the same container ID as the
	// built-in container and the Patch flag, and only contains the deleted chunk entries. There are no compression
	// blocks and no partitions, so no .ucas file is written. When mounted above the built-in container it hides the
	// deleted chunks. Built-in containers without any deleted chunk don't get a patch container.
	for (int32 ContainerIndex = 0; ContainerIndex < ExistingTocs.Num(); ++ContainerIndex)
	{
		const FIoStoreTocResource&	ExistingToc				= ExistingTocs[ContainerIndex];
		const TSet<FIoChunkId>&		ChunkIdsToMarkAsDeleted	= ChunkIdsToMarkAsDeletedByContainer[ContainerIndex];
		const FString&				UTocPath				= UTocPaths[ContainerIndex];
		const FString&				PatchedUTocPath			= PatchedUTocPaths[ContainerIndex];
		const FString				UCasPath				= FPaths::ChangeExtension(PatchedUTocPath, TEXT(".ucas"));

		// Remove the output of a previous patch, including a .ucas from older patches. A patch container must never
		// have a .ucas file.
		for (const FString& Path : { PatchedUTocPath, UCasPath })
		{
			if (!IFileManager::Get().Delete(*Path, false, true, true) && IFileManager::Get().FileExists(*Path))
			{
				return FIoStatusBuilder(EIoErrorCode::WriteError) << TEXT("Failed to delete '") << Path << TEXT("'");
			}
		}

		if (ChunkIdsToMarkAsDeleted.IsEmpty())
		{
			continue;
		}

		// Copy the deleted entries from the built-in TOC and drop the source hash, the patch container carries no data.
		FIoStoreTocResource DeletedChunksToc;
		DeletedChunksToc.Header				= ExistingToc.Header;
		DeletedChunksToc.CompressionMethods	= ExistingToc.CompressionMethods;

		for (int32 Index = 0; Index < ExistingToc.ChunkIds.Num(); ++Index)
		{
			if (ChunkIdsToMarkAsDeleted.Contains(ExistingToc.ChunkIds[Index]))
			{
				DeletedChunksToc.ChunkIds.Add(ExistingToc.ChunkIds[Index]);
				DeletedChunksToc.ChunkOffsetLengths.Add(ExistingToc.ChunkOffsetLengths[Index]);
				FIoStoreTocEntryMeta& ChunkMeta = DeletedChunksToc.ChunkMetas.Add_GetRef(ExistingToc.ChunkMetas[Index]);
				EnumRemoveFlags(ChunkMeta.Flags, FIoStoreTocEntryMetaFlags::HasSourceHash);
				DeletedChunksToc.PatchFlags.Add(EIoStoreTocPatchFlags::Deleted);
			}
		}

		// The container isn't indexed since there is no directory index. A signed built-in container is either signed
		// with the provided key or, when signing is skipped (no key on the client), written unsigned. Unsigned patch
		// containers are accepted by FIoStoreTocResource::Read as long as they are deletion-only.
		FIoContainerSettings ContainerSettings;
		ContainerSettings.ContainerId		= ExistingToc.Header.ContainerId;
		ContainerSettings.ContainerFlags	= ExistingToc.Header.ContainerFlags | EIoContainerFlags::Patch;
		EnumRemoveFlags(ContainerSettings.ContainerFlags, EIoContainerFlags::Indexed);
		ContainerSettings.EncryptionKeyGuid	= ExistingToc.Header.EncryptionKeyGuid;
		ContainerSettings.EncryptionMethod	= ExistingToc.Header.EncryptionMethod;
		ContainerSettings.SigningKey		= InvalidRSAKeyHandle;

		// The patch container's TOC sections are encrypted with the built-in container's key
		if (EnumHasAnyFlags(ExistingToc.Header.ContainerFlags, EIoContainerFlags::Encrypted))
		{
			const FAES::FAESKey* Key = Options.DecryptionKeys.Find(ExistingToc.Header.EncryptionKeyGuid);

			if (Key == nullptr)
			{
				return FIoStatusBuilder(EIoErrorCode::InvalidEncryptionKey)
					<< TEXT("Missing encryption key to write the patch container for '") << UTocPath << TEXT("'");
			}

			ContainerSettings.EncryptionKey = *Key;
		}

		if (ContainerSettings.IsSigned())
		{
			if (Options.bSkipSigning)
			{
				EnumRemoveFlags(ContainerSettings.ContainerFlags, EIoContainerFlags::Signed);
			}
			else if (Options.SigningKey == InvalidRSAKeyHandle)
			{
				return FIoStatusBuilder(EIoErrorCode::SignatureError)
					<< TEXT("No signing key provided for signed container '") << UTocPath << TEXT("'");
			}
			else
			{
				ContainerSettings.SigningKey = Options.SigningKey;
			}
		}

		const uint32 CompressionBlockSize = ExistingToc.Header.CompressionBlockSize;
		if (TIoStatusOr<uint64> WriteResult = FIoStoreTocResource::Write(*PatchedUTocPath, DeletedChunksToc, CompressionBlockSize, 0, ContainerSettings); !WriteResult.IsOk())
		{
			return WriteResult.Status();
		}
	}

	// Step 6: Write the patched on-demand TOC(s). Each one is written to a temporary file and moved into place so a
	// failed write never leaves a partial TOC behind.
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const FString& PatchedOnDemandTocPath		= Inputs[InputIndex].OnDemandToc.OutputPath;
		const FString TempPatchedOnDemandTocPath	= PatchedOnDemandTocPath + TEXT(".tmp");
		if (TIoStatusOr<uint64> WriteResult = Writers[InputIndex].Write(TempPatchedOnDemandTocPath); !WriteResult.IsOk())
		{
			IFileManager::Get().Delete(*TempPatchedOnDemandTocPath);
			return WriteResult.Status();
		}

		if (!IFileManager::Get().Move(*PatchedOnDemandTocPath, *TempPatchedOnDemandTocPath, true, true))
		{
			IFileManager::Get().Delete(*TempPatchedOnDemandTocPath);
			return FIoStatusBuilder(EIoErrorCode::WriteError)
				<< TEXT("Failed to move '") << TempPatchedOnDemandTocPath << TEXT("' to '") << PatchedOnDemandTocPath << TEXT("'");
		}
	}

	// Step 7: Move the original on-demand TOC(s) to .ubackup. Only the patched TOC is mounted, and the backup is used
	// to verify the patch and to restore the original TOC when the patch is rolled back.
	if (Options.bKeepBackup)
	{
		for (const FOnDemandTocPatchInput& Input : Inputs)
		{
			const FString BackupPath = GetOnDemandBackupTocPath(Input.OnDemandToc.InputPath);
			if (!IFileManager::Get().Move(*BackupPath, *Input.OnDemandToc.InputPath, true, true))
			{
				return FIoStatusBuilder(EIoErrorCode::WriteError)
					<< TEXT("Failed to move '") << Input.OnDemandToc.InputPath << TEXT("' to '") << BackupPath << TEXT("'");
			}
		}
	}

	// Step 8: Write the patch info last, it marks the patch as complete. It records the hash of every file the
	// patch depends on: the patched and backup on-demand TOC(s), the built-in container TOC(s) and the patch
	// container(s). FOnDemandPatchInfo::Verify checks these before the patch is mounted, so any change to the
	// files, including an update of the built-in content, invalidates the patch.
	if (bWritePatchInfo)
	{
		FOnDemandPatchInfo PatchInfo;
		for (const FOnDemandTocPatchInput& Input : Inputs)
		{
			FString RelPath = Input.OnDemandToc.InputPath;
			FPaths::MakePathRelativeTo(RelPath, *Options.PatchInfoPath);

			FOnDemandPatchInfo::FOnDemandTocEntry& Entry = PatchInfo.OnDemandTocs.Add_GetRef(FOnDemandPatchInfo::FOnDemandTocEntry{ .RelPath = MoveTemp(RelPath) });
			if (FIoStatus Status = HashFileChecked(Input.OnDemandToc.OutputPath, Entry.PatchedHash); !Status.IsOk())
			{
				return Status;
			}
			if (FIoStatus Status = HashFileChecked(GetOnDemandBackupTocPath(Input.OnDemandToc.InputPath), Entry.BackupHash); !Status.IsOk())
			{
				return Status;
			}
		}

		for (int32 ContainerIndex = 0; ContainerIndex < UTocPaths.Num(); ++ContainerIndex)
		{
			FOnDemandPatchInfo::FFileEntry& BuiltInUToc = PatchInfo.BuiltInUTocs.Add_GetRef(FOnDemandPatchInfo::FFileEntry{ .Name = FPaths::GetCleanFilename(UTocPaths[ContainerIndex]) });
			if (FIoStatus Status = HashFileChecked(UTocPaths[ContainerIndex], BuiltInUToc.Hash); !Status.IsOk())
			{
				return Status;
			}

			const FString& PatchedUTocPath = PatchedUTocPaths[ContainerIndex];
			if (IFileManager::Get().FileExists(*PatchedUTocPath))
			{
				FOnDemandPatchInfo::FFileEntry& PatchedUToc = PatchInfo.PatchedUTocs.Add_GetRef(FOnDemandPatchInfo::FFileEntry{ .Name = FPaths::GetCleanFilename(PatchedUTocPath) });
				if (FIoStatus Status = HashFileChecked(PatchedUTocPath, PatchedUToc.Hash); !Status.IsOk())
				{
					return Status;
				}
			}
		}

		if (FIoStatus Status = PatchInfo.Save(Options.PatchInfoPath); !Status.IsOk())
		{
			return Status;
		}
	}

	return Results;
}

// Verifies that the patched on-demand TOC only references partitions that exist in the original (backup) TOC,
// i.e. that patching only removed chunks and never introduced data that wasn't part of the original module.
FIoStatus VerifyPatchedOnDemandContainerToc(const TCHAR* OnDemandTocPath, const TCHAR* OnDemandBackupTocPath)
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V2;

	TRACE_CPUPROFILER_EVENT_SCOPE(VerifyPatchedOnDemandContainerToc);

	TIoStatusOr<FOnDemandTocReader> MaybeBackupReader = FOnDemandTocReader::Read(OnDemandBackupTocPath);
	if (MaybeBackupReader.IsOk() == false)
	{
		return MaybeBackupReader.Status();
	}
	const FOnDemandTocReader BackupReader = MaybeBackupReader.ConsumeValueOrDie();

	TIoStatusOr<FOnDemandTocReader> MaybePatchedReader = FOnDemandTocReader::Read(OnDemandTocPath);
	if (MaybePatchedReader.IsOk() == false)
	{
		return MaybePatchedReader.Status();
	}
	const FOnDemandTocReader PatchedReader = MaybePatchedReader.ConsumeValueOrDie();

	for (const FOnDemandContainerEntry& PatchedEntry : PatchedReader.Containers())
	{
		const FOnDemandContainerEntry* BackupEntry = BackupReader.Containers().FindByPredicate(
			[&PatchedEntry](const FOnDemandContainerEntry& Entry) { return Entry.ContainerId == PatchedEntry.ContainerId; });
		if (BackupEntry == nullptr)
		{
			return FIoStatusBuilder(EIoErrorCode::NotFound)
				<< TEXT("Container ") << LexToString(PatchedEntry.ContainerId) << TEXT(" of '") << OnDemandTocPath
				<< TEXT("' is missing from '") << OnDemandBackupTocPath << TEXT("'");
		}

		FOnDemandTocStorage BackupStorage;
		TIoStatusOr<FOnDemandContainerTocView> MaybeBackupView = BackupReader.ReadContainer(*BackupEntry, BackupStorage, EOnDemandTocReaderOptions::None);
		if (MaybeBackupView.IsOk() == false)
		{
			return MaybeBackupView.Status();
		}
		const FOnDemandContainerTocView BackupView = MaybeBackupView.ConsumeValueOrDie();

		TSet<FOnDemandPartitionHash> BackupHashes;
		BackupHashes.Reserve(BackupView.PartitionEntries.Num());
		for (const FOnDemandPartitionEntry& Partition : BackupView.PartitionEntries)
		{
			BackupHashes.Add(Partition.Hash);
		}

		FOnDemandTocStorage PatchedStorage;
		TIoStatusOr<FOnDemandContainerTocView> MaybePatchedView = PatchedReader.ReadContainer(PatchedEntry, PatchedStorage, EOnDemandTocReaderOptions::None);
		if (MaybePatchedView.IsOk() == false)
		{
			return MaybePatchedView.Status();
		}
		const FOnDemandContainerTocView PatchedView = MaybePatchedView.ConsumeValueOrDie();

		for (const FOnDemandPartitionEntry& Partition : PatchedView.PartitionEntries)
		{
			if (BackupHashes.Contains(Partition.Hash) == false)
			{
				return FIoStatusBuilder(EIoErrorCode::CorruptToc)
					<< TEXT("Partition hash ") << LexToString(Partition.Hash) << TEXT(" in '") << OnDemandTocPath
					<< TEXT("' does not exist in '") << OnDemandBackupTocPath << TEXT("'");
			}
		}
	}

	return FIoStatus::Ok;
}

////////////////////////////////////////////////////////////////////////////////
TIoStatusOr<FOnDemandPatchInfo> FOnDemandPatchInfo::Load(const FString& PatchInfoPath)
{
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*PatchInfoPath));
	if (!Reader)
	{
		return FIoStatusBuilder(EIoErrorCode::NotFound) << TEXT("Failed to open patch info '") << *PatchInfoPath << TEXT("'");
	}

	FCbField Field = LoadAndValidateCompactBinary(*Reader, FUniqueBuffer::Alloc, ECbValidateMode::Default);
	if (Field.HasError() || !Field.IsObject())
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Patch info '") << *PatchInfoPath << TEXT("' is not valid");
	}

	const FCbObject Object = Field.AsObject();
	FOnDemandPatchInfo Loaded;
	for (FCbFieldView EntryField : Object[UTF8TEXTVIEW("OnDemandTocs")].AsArrayView())
	{
		const FCbObjectView Entry = EntryField.AsObjectView();
		Loaded.OnDemandTocs.Add(FOnDemandTocEntry
		{
			.RelPath		= FString(Entry[UTF8TEXTVIEW("RelPath")].AsString()),
			.PatchedHash	= Entry[UTF8TEXTVIEW("PatchedHash")].AsHash(),
			.BackupHash		= Entry[UTF8TEXTVIEW("BackupHash")].AsHash()
		});
	}

	auto LoadFileEntries = [&Object](FUtf8StringView Name, TArray<FFileEntry>& OutEntries)
	{
		for (FCbFieldView EntryField : Object[Name].AsArrayView())
		{
			const FCbObjectView Entry = EntryField.AsObjectView();
			OutEntries.Add(FFileEntry
			{
				.Name = FString(Entry[UTF8TEXTVIEW("Name")].AsString()),
				.Hash = Entry[UTF8TEXTVIEW("Hash")].AsHash()
			});
		}
	};
	LoadFileEntries(UTF8TEXTVIEW("PatchedUTocs"), Loaded.PatchedUTocs);
	LoadFileEntries(UTF8TEXTVIEW("BuiltInUTocs"), Loaded.BuiltInUTocs);

	// A patch info with missing or zero entries is treated as corrupt, never as an empty patch.
	auto IsValidOnDemandTocEntry = [](const FOnDemandTocEntry& Entry) { return !Entry.RelPath.IsEmpty() && !Entry.PatchedHash.IsZero() && !Entry.BackupHash.IsZero(); };
	auto IsValidFileEntry = [](const FFileEntry& Entry) { return !Entry.Name.IsEmpty() && !Entry.Hash.IsZero(); };
	const bool bIsComplete = !Loaded.OnDemandTocs.IsEmpty() && !Loaded.BuiltInUTocs.IsEmpty()
		&& Algo::AllOf(Loaded.OnDemandTocs, IsValidOnDemandTocEntry)
		&& Algo::AllOf(Loaded.PatchedUTocs, IsValidFileEntry)
		&& Algo::AllOf(Loaded.BuiltInUTocs, IsValidFileEntry);

	if (bIsComplete == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Patch info '") << *PatchInfoPath << TEXT("' is incomplete");
	}

	return Loaded;
}

FIoStatus FOnDemandPatchInfo::Save(const FString& PatchInfoPath) const
{
	FCbWriter Writer;
	Writer.BeginObject();
	Writer.BeginArray(UTF8TEXTVIEW("OnDemandTocs"));
	for (const FOnDemandTocEntry& Entry : OnDemandTocs)
	{
		Writer.BeginObject();
		Writer.AddString(UTF8TEXTVIEW("RelPath"), FStringView(Entry.RelPath));
		Writer.AddHash(UTF8TEXTVIEW("PatchedHash"), Entry.PatchedHash);
		Writer.AddHash(UTF8TEXTVIEW("BackupHash"), Entry.BackupHash);
		Writer.EndObject();
	}
	Writer.EndArray();

	auto SaveFileEntries = [&Writer](FUtf8StringView Name, const TArray<FFileEntry>& Entries)
	{
		Writer.BeginArray(Name);
		for (const FFileEntry& Entry : Entries)
		{
			Writer.BeginObject();
			Writer.AddString(UTF8TEXTVIEW("Name"), FStringView(Entry.Name));
			Writer.AddHash(UTF8TEXTVIEW("Hash"), Entry.Hash);
			Writer.EndObject();
		}
		Writer.EndArray();
	};
	SaveFileEntries(UTF8TEXTVIEW("PatchedUTocs"), PatchedUTocs);
	SaveFileEntries(UTF8TEXTVIEW("BuiltInUTocs"), BuiltInUTocs);
	Writer.EndObject();

	TUniquePtr<FArchive> FileWriter(IFileManager::Get().CreateFileWriter(*PatchInfoPath));
	if (!FileWriter)
	{
		return FIoStatusBuilder(EIoErrorCode::WriteError) << TEXT("Failed to create patch info '") << *PatchInfoPath << TEXT("'");
	}

	Writer.Save(*FileWriter);
	if (!FileWriter->Close())
	{
		return FIoStatusBuilder(EIoErrorCode::WriteError) << TEXT("Failed to write patch info '") << *PatchInfoPath << TEXT("'");
	}

	return FIoStatus::Ok;
}

FIoStatus FOnDemandPatchInfo::Verify(const FString& PatchInfoPath, TConstArrayView<FOnDemandTocPatchInput> Inputs) const
{
	IFileManager& FileManager = IFileManager::Get();

	auto Mismatch = [&PatchInfoPath](const FString& Path) -> FIoStatus
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Patch info '") << *PatchInfoPath << TEXT("' doesn't match '") << *Path << TEXT("'");
	};

	TIoStatusOr<FOnDemandTocPatchContainers> MaybeContainers = GetPatchContainers(Inputs);
	if (!MaybeContainers.IsOk())
	{
		return MaybeContainers.Status();
	}
	const FOnDemandTocPatchContainers Containers = MaybeContainers.ConsumeValueOrDie();

	// Verify the on-demand TOC(s). For each input the recorded path must match, the original TOC must have been
	// moved to the backup, and both the patched and backup TOC must have the recorded hashes. The patched TOC must
	// differ from the backup and only reference partitions of the backup.
	const FString PatchInfoDir = FPaths::GetPath(PatchInfoPath);
	if (OnDemandTocs.Num() != Inputs.Num())
	{
		return Mismatch(PatchInfoDir);
	}

	for (int32 Index = 0; Index < OnDemandTocs.Num(); ++Index)
	{
		const FOnDemandTocEntry&		Entry					= OnDemandTocs[Index];
		const FOnDemandTocPatchInput&	Input					= Inputs[Index];
		const FString&					OnDemandTocPath			= Input.OnDemandToc.InputPath;
		const FString&					PatchedOnDemandTocPath	= Input.OnDemandToc.OutputPath;
		const FString					OnDemandBackupTocPath	= GetOnDemandBackupTocPath(OnDemandTocPath);

		if (!FPaths::IsSamePath(FPaths::Combine(PatchInfoDir, Entry.RelPath), OnDemandTocPath)
			|| FileManager.FileExists(*OnDemandTocPath)
			|| Entry.PatchedHash != HashFile(*PatchedOnDemandTocPath)
			|| Entry.BackupHash != HashFile(*OnDemandBackupTocPath))
		{
			return Mismatch(OnDemandTocPath);
		}

		if (Entry.PatchedHash == Entry.BackupHash)
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("'") << *PatchedOnDemandTocPath << TEXT("' is identical to its backup, it was not patched");
		}

		if (FIoStatus Status = VerifyPatchedOnDemandContainerToc(*PatchedOnDemandTocPath, *OnDemandBackupTocPath); !Status.IsOk())
		{
			return Status;
		}
	}

	// Verify the built-in container TOC(s). A changed built-in container, e.g. after a game update, invalidates the
	// patch since the removed chunks may no longer exist or match.
	if (BuiltInUTocs.Num() != Containers.UTocPaths.Num())
	{
		return Mismatch(PatchInfoDir);
	}

	for (int32 Index = 0; Index < BuiltInUTocs.Num(); ++Index)
	{
		const FString& UTocPath = Containers.UTocPaths[Index];
		if (BuiltInUTocs[Index].Name != FPaths::GetCleanFilename(UTocPath) || BuiltInUTocs[Index].Hash != HashFile(*UTocPath))
		{
			return Mismatch(UTocPath);
		}
	}

	// Verify the patch container(s). A recorded patch container must have the recorded hash and no .ucas file. A
	// built-in container without a recorded patch container must not have one on disk.
	for (const FString& PatchedUTocPath : Containers.PatchedUTocPaths)
	{
		const FFileEntry* PatchedUToc = PatchedUTocs.FindByPredicate(
			[Name = FPaths::GetCleanFilename(PatchedUTocPath)](const FFileEntry& Entry) { return Entry.Name == Name; });
		const bool bPatchedUTocMatches = PatchedUToc
			? PatchedUToc->Hash == HashFile(*PatchedUTocPath) && !FileManager.FileExists(*FPaths::ChangeExtension(PatchedUTocPath, TEXT(".ucas")))
			: !FileManager.FileExists(*PatchedUTocPath);
		if (bPatchedUTocMatches == false)
		{
			return Mismatch(PatchedUTocPath);
		}
	}

	// Every recorded patch container must belong to one of the inputs.
	if (!Algo::AllOf(PatchedUTocs, [&Containers](const FFileEntry& Entry)
		{
			return Containers.PatchedUTocPaths.ContainsByPredicate([&Entry](const FString& Path) { return FPaths::GetCleanFilename(Path) == Entry.Name; });
		}))
	{
		return Mismatch(PatchInfoDir);
	}

	return FIoStatus::Ok;
}

#if WITH_IOSTORE_ONDEMAND_TESTS

namespace OnDemandPatchTests
{

using namespace UE::IoStore::Serialization;
using namespace UE::IoStore::Serialization::V2;

static constexpr uint32 TestCompressionBlockSize = 64 << 10;

struct FTestChunk
{
	FIoChunkId		ChunkId;
	TArray<uint8>	Data;
};

struct FTestOnDemandContainer
{
	FString				Name;
	FIoContainerId		ContainerId;
	TArray<FTestChunk>	Chunks;
};

struct FTestReadContainer
{
	FIoContainerId		ContainerId;
	uint32				ContainerFlags = 0;
	TArray<FIoChunkId>	ChunkIds;
};

static FTestChunk MakeTestChunk(uint64 PackageIdValue, EIoChunkType ChunkType, uint8 Seed)
{
	FTestChunk Chunk;
	Chunk.ChunkId = IsBulkDataType(ChunkType)
		? CreateBulkDataIoChunkId(PackageIdValue, 0, 0, ChunkType)
		: CreateIoChunkId(PackageIdValue, 0, ChunkType);
	Chunk.Data.SetNumUninitialized(64);
	for (int32 Index = 0; Index < Chunk.Data.Num(); ++Index)
	{
		Chunk.Data[Index] = uint8(Seed + Index);
	}
	return Chunk;
}

static void WriteTestContainer(const FString& UTocPath, const FIoContainerId& ContainerId, TConstArrayView<FTestChunk> Chunks)
{
	FIoStoreTocResource Toc;
	Toc.CompressionMethods.Add(NAME_None);

	TArray<uint8> ContainerData;
	for (int32 Index = 0; Index < Chunks.Num(); ++Index)
	{
		const FTestChunk& Chunk = Chunks[Index];
		const uint32 ChunkSize = uint32(Chunk.Data.Num());

		Toc.ChunkIds.Add(Chunk.ChunkId);
		FIoOffsetAndLength& OffsetLength = Toc.ChunkOffsetLengths.AddDefaulted_GetRef();
		OffsetLength.SetOffset(uint64(Index) * TestCompressionBlockSize);
		OffsetLength.SetLength(ChunkSize);
		Toc.ChunkMetas.AddDefaulted();

		FIoStoreTocCompressedBlockEntry& Block = Toc.CompressionBlocks.AddZeroed_GetRef();
		Block.SetOffset(uint64(ContainerData.Num()));
		Block.SetCompressedSize(ChunkSize);
		Block.SetUncompressedSize(ChunkSize);
		Block.SetCompressionMethodIndex(0);

		ContainerData.Append(Chunk.Data);
	}

	FIoContainerSettings ContainerSettings;
	ContainerSettings.ContainerId = ContainerId;

	REQUIRE(FIoStoreTocResource::Write(*UTocPath, Toc, TestCompressionBlockSize, 0, ContainerSettings).IsOk());
	REQUIRE(FFileHelper::SaveArrayToFile(ContainerData, *FPaths::ChangeExtension(UTocPath, TEXT(".ucas"))));
}

static void WriteTestOnDemandToc(const FString& OnDemandTocPath, TConstArrayView<FTestOnDemandContainer> Containers)
{
	FOnDemandTocWriter Writer;
	Writer.SetMetadata(TEXT("Test"), TEXT("Test"));

	for (const FTestOnDemandContainer& Container : Containers)
	{
		Writer.BeginContainer(Container.Name, Container.ContainerId, FIoHash::Zero, FGuid(), TestCompressionBlockSize, 0,
			EOnDemandContainerEntryFlags::None, FIoBuffer());

		const int32 Partition = Writer.BeginPartition();
		for (const FTestChunk& Chunk : Container.Chunks)
		{
			const uint32		BlockSize = uint32(Chunk.Data.Num());
			const FIoBlockHash	BlockHash = 0;
			Writer.AddChunk(Partition, Chunk.ChunkId, FIoBuffer(FIoBuffer::Clone, Chunk.Data.GetData(), uint64(Chunk.Data.Num())),
				MakeArrayView(&BlockSize, 1), MakeArrayView(&BlockHash, 1), uint64(Chunk.Data.Num()));
		}

		FIoHash PartitionHash;
		Writer.EndPartition(Partition, PartitionHash);
		Writer.EndContainer(NAME_None);
	}

	REQUIRE(Writer.Write(OnDemandTocPath).IsOk());
}

static TArray<FTestReadContainer> ReadTestOnDemandToc(const FString& OnDemandTocPath)
{
	TIoStatusOr<FOnDemandTocReader> MaybeReader = FOnDemandTocReader::Read(OnDemandTocPath);
	REQUIRE(MaybeReader.IsOk());
	const FOnDemandTocReader Reader = MaybeReader.ConsumeValueOrDie();

	TArray<FTestReadContainer> Containers;
	for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
	{
		FOnDemandTocStorage Storage;
		TIoStatusOr<FOnDemandContainerTocView> MaybeView = Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None);
		REQUIRE(MaybeView.IsOk());
		const FOnDemandContainerTocView ContainerToc = MaybeView.ConsumeValueOrDie();

		FTestReadContainer& Container	= Containers.AddDefaulted_GetRef();
		Container.ContainerId			= ContainerEntry.ContainerId;
		Container.ContainerFlags		= ContainerEntry.ContainerFlags;
		Container.ChunkIds				= TArray<FIoChunkId>(ContainerToc.ChunkIds);
	}

	return Containers;
}

static bool HasPatchFlag(const FTestReadContainer& Container)
{
	return (Container.ContainerFlags & uint32(EOnDemandContainerEntryFlags::Patch)) != 0;
}

static bool ContainsExactly(TConstArrayView<FIoChunkId> Actual, std::initializer_list<FIoChunkId> Expected)
{
	if (Actual.Num() != int32(Expected.size()))
	{
		return false;
	}

	for (const FIoChunkId& ChunkId : Expected)
	{
		if (!Actual.Contains(ChunkId))
		{
			return false;
		}
	}

	return true;
}

static TIoStatusOr<FOnDemandTocPatchResult> PatchTestToc(
	const FString& OnDemandTocPath,
	const FString& PatchedOnDemandTocPath,
	TArray<FOnDemandPatchPaths> UTocs,
	const FOnDemandTocPatchOptions& Options = FOnDemandTocPatchOptions())
{
	const FOnDemandTocPatchInput Input
	{
		.OnDemandToc	= { .InputPath = OnDemandTocPath, .OutputPath = PatchedOnDemandTocPath },
		.UTocs			= MoveTemp(UTocs)
	};

	TIoStatusOr<TArray<FOnDemandTocPatchResult>> MaybeResults = PatchOnDemandContainerTocs(MakeArrayView(&Input, 1), Options);
	if (!MaybeResults.IsOk())
	{
		return MaybeResults.Status();
	}
	return MaybeResults.ValueOrDie()[0];
}

} // namespace OnDemandPatchTests

TEST_CASE("IoStore::OnDemand::PatchOnDemandContainerTocs", "[IoStoreOnDemand][Patch]")
{
	using namespace OnDemandPatchTests;

	FScopedTemporaryDirectory TempDir;
	REQUIRE(TempDir.IsValid());

	const FString			UTocPath				= FPaths::Combine(TempDir.GetPath(), TEXT("pakchunkTest.utoc"));
	const FString			OnDemandTocPath			= FPaths::Combine(TempDir.GetPath(), TEXT("plugin.uondemandtoc"));
	const FString			PatchedOnDemandTocPath	= FPaths::Combine(TempDir.GetPath(), TEXT("plugin_p.uondemandtoc"));
	const FString			BackupTocPath			= FPaths::Combine(TempDir.GetPath(), TEXT("plugin.ubackup"));
	const FString			PatchedUTocPath			= FPaths::Combine(TempDir.GetPath(), TEXT("builtinpatch_pakchunkTest_p.utoc"));
	const FIoContainerId	ContainerId				= FIoContainerId::FromName(TEXT("pakchunkTest"));
	const FIoContainerId	OnDemandContainerId		= FIoContainerId::FromName(TEXT("plugin"));

	SECTION("PatchesPerChunk")
	{
		const FTestChunk UnchangedExport	= MakeTestChunk(1, EIoChunkType::ExportBundleData, 1);
		const FTestChunk UnchangedBulk		= MakeTestChunk(1, EIoChunkType::BulkData, 2);
		const FTestChunk ChangedOldExport	= MakeTestChunk(2, EIoChunkType::ExportBundleData, 3);
		const FTestChunk ChangedNewExport	= MakeTestChunk(2, EIoChunkType::ExportBundleData, 30);
		const FTestChunk ChangedPackageBulk	= MakeTestChunk(2, EIoChunkType::BulkData, 4);
		const FTestChunk ChangedOldBulk		= MakeTestChunk(3, EIoChunkType::BulkData, 5);
		const FTestChunk ChangedNewBulk		= MakeTestChunk(3, EIoChunkType::BulkData, 50);
		const FTestChunk NewExport			= MakeTestChunk(4, EIoChunkType::ExportBundleData, 6);

		WriteTestContainer(UTocPath, ContainerId,
			{ UnchangedExport, UnchangedBulk, ChangedOldExport, ChangedPackageBulk, ChangedOldBulk });
		WriteTestOnDemandToc(OnDemandTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("plugin"),
				.ContainerId	= OnDemandContainerId,
				.Chunks			= { UnchangedExport, UnchangedBulk, ChangedNewExport, ChangedPackageBulk, ChangedNewBulk, NewExport }
			}});

		TIoStatusOr<FOnDemandTocPatchResult> MaybeResult = PatchTestToc(OnDemandTocPath, PatchedOnDemandTocPath, { { UTocPath, PatchedUTocPath } });
		REQUIRE(MaybeResult.IsOk());

		const FOnDemandTocPatchResult& Result = MaybeResult.ValueOrDie();
		CHECK(Result.OriginalChunkCount == 6);
		CHECK(Result.RemovedEncodedBytes == 192);
		CHECK(Result.PatchedChunkCount == 3);
		CHECK(Result.DeletedChunkCount == 2);

		const TArray<FTestReadContainer> Containers = ReadTestOnDemandToc(PatchedOnDemandTocPath);
		REQUIRE(Containers.Num() == 1);
		CHECK(HasPatchFlag(Containers[0]));
		CHECK(ContainsExactly(Containers[0].ChunkIds, { ChangedNewExport.ChunkId, ChangedNewBulk.ChunkId, NewExport.ChunkId }));

		const TArray<FTestReadContainer> OriginalContainers = ReadTestOnDemandToc(OnDemandTocPath);
		REQUIRE(OriginalContainers.Num() == 1);
		CHECK(OriginalContainers[0].ChunkIds.Num() == 6);
		CHECK(IFileManager::Get().FileExists(*BackupTocPath) == false);

		FIoStoreTocResource PatchedToc;
		REQUIRE(FIoStoreTocResource::Read(*PatchedUTocPath, EIoStoreTocReadOptions::ReadAll, PatchedToc).IsOk());
		CHECK(PatchedToc.Header.ContainerId == ContainerId);
		CHECK(EnumHasAnyFlags(PatchedToc.Header.ContainerFlags, EIoContainerFlags::Patch));
		CHECK(ContainsExactly(PatchedToc.ChunkIds, { ChangedOldExport.ChunkId, ChangedOldBulk.ChunkId }));
		REQUIRE(PatchedToc.PatchFlags.Num() == PatchedToc.ChunkIds.Num());
		for (EIoStoreTocPatchFlags PatchFlags : PatchedToc.PatchFlags)
		{
			CHECK(EnumHasAnyFlags(PatchFlags, EIoStoreTocPatchFlags::Deleted));
		}

		CHECK(PatchedToc.Header.PartitionCount == 0);
		CHECK(IFileManager::Get().FileExists(*FPaths::ChangeExtension(PatchedUTocPath, TEXT(".ucas"))) == false);
	}

	SECTION("PatchesAllContainers")
	{
		const FIoContainerId	OtherContainerId	= FIoContainerId::FromName(TEXT("pluginother"));
		const FTestChunk		UnchangedExport		= MakeTestChunk(1, EIoChunkType::ExportBundleData, 1);
		const FTestChunk		UnchangedBulk		= MakeTestChunk(1, EIoChunkType::BulkData, 2);
		const FTestChunk		ChangedOldBulk		= MakeTestChunk(2, EIoChunkType::BulkData, 3);
		const FTestChunk		ChangedNewBulk		= MakeTestChunk(2, EIoChunkType::BulkData, 30);
		const FTestChunk		NewExport			= MakeTestChunk(3, EIoChunkType::ExportBundleData, 4);

		WriteTestContainer(UTocPath, ContainerId, { UnchangedExport, UnchangedBulk, ChangedOldBulk });
		WriteTestOnDemandToc(OnDemandTocPath,
			{
				FTestOnDemandContainer
				{
					.Name			= TEXT("plugin"),
					.ContainerId	= OnDemandContainerId,
					.Chunks			= { UnchangedExport, NewExport }
				},
				FTestOnDemandContainer
				{
					.Name			= TEXT("pluginother"),
					.ContainerId	= OtherContainerId,
					.Chunks			= { UnchangedBulk, ChangedNewBulk }
				}
			});

		TIoStatusOr<FOnDemandTocPatchResult> MaybeResult = PatchTestToc(OnDemandTocPath, PatchedOnDemandTocPath, { { UTocPath, PatchedUTocPath } });
		REQUIRE(MaybeResult.IsOk());
		CHECK(MaybeResult.ValueOrDie().OriginalChunkCount == 4);
		CHECK(MaybeResult.ValueOrDie().PatchedChunkCount == 2);
		CHECK(MaybeResult.ValueOrDie().DeletedChunkCount == 1);

		const TArray<FTestReadContainer> Containers = ReadTestOnDemandToc(PatchedOnDemandTocPath);
		REQUIRE(Containers.Num() == 2);

		CHECK(Containers[0].ContainerId == OnDemandContainerId);
		CHECK(HasPatchFlag(Containers[0]));
		CHECK(ContainsExactly(Containers[0].ChunkIds, { NewExport.ChunkId }));

		CHECK(Containers[1].ContainerId == OtherContainerId);
		CHECK(HasPatchFlag(Containers[1]));
		CHECK(ContainsExactly(Containers[1].ChunkIds, { ChangedNewBulk.ChunkId }));

		FIoStoreTocResource PatchedToc;
		REQUIRE(FIoStoreTocResource::Read(*PatchedUTocPath, EIoStoreTocReadOptions::ReadAll, PatchedToc).IsOk());
		CHECK(ContainsExactly(PatchedToc.ChunkIds, { ChangedOldBulk.ChunkId }));
	}

	SECTION("KeepsPackageDataOfPackagesWithChangedBulkData")
	{
		const FTestChunk UnchangedExport	= MakeTestChunk(1, EIoChunkType::ExportBundleData, 1);
		const FTestChunk UnchangedBulk		= MakeTestChunk(1, EIoChunkType::MemoryMappedBulkData, 2);
		const FTestChunk ChangedOldBulk		= MakeTestChunk(1, EIoChunkType::BulkData, 3);
		const FTestChunk ChangedNewBulk		= MakeTestChunk(1, EIoChunkType::BulkData, 30);
		const FTestChunk OtherExport		= MakeTestChunk(2, EIoChunkType::ExportBundleData, 4);
		const FTestChunk OtherBulk			= MakeTestChunk(2, EIoChunkType::BulkData, 5);

		WriteTestContainer(UTocPath, ContainerId, { UnchangedExport, UnchangedBulk, ChangedOldBulk, OtherExport, OtherBulk });
		WriteTestOnDemandToc(OnDemandTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("plugin"),
				.ContainerId	= OnDemandContainerId,
				.Chunks			= { UnchangedExport, UnchangedBulk, ChangedNewBulk, OtherExport, OtherBulk }
			}});

		TIoStatusOr<FOnDemandTocPatchResult> MaybeResult = PatchTestToc(OnDemandTocPath, PatchedOnDemandTocPath, { { UTocPath, PatchedUTocPath } });
		REQUIRE(MaybeResult.IsOk());
		CHECK(MaybeResult.ValueOrDie().OriginalChunkCount == 5);
		CHECK(MaybeResult.ValueOrDie().PatchedChunkCount == 2);
		CHECK(MaybeResult.ValueOrDie().DeletedChunkCount == 1);

		const TArray<FTestReadContainer> Containers = ReadTestOnDemandToc(PatchedOnDemandTocPath);
		REQUIRE(Containers.Num() == 1);
		CHECK(ContainsExactly(Containers[0].ChunkIds, { UnchangedExport.ChunkId, ChangedNewBulk.ChunkId }));

		FIoStoreTocResource PatchedToc;
		REQUIRE(FIoStoreTocResource::Read(*PatchedUTocPath, EIoStoreTocReadOptions::ReadAll, PatchedToc).IsOk());
		CHECK(ContainsExactly(PatchedToc.ChunkIds, { ChangedOldBulk.ChunkId }));
	}

	SECTION("SkipsPatchedUTocWithoutDeletedChunks")
	{
		const FTestChunk UnchangedExport	= MakeTestChunk(1, EIoChunkType::ExportBundleData, 1);
		const FTestChunk NewExport			= MakeTestChunk(2, EIoChunkType::ExportBundleData, 2);

		WriteTestContainer(UTocPath, ContainerId, { UnchangedExport });
		WriteTestOnDemandToc(OnDemandTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("plugin"),
				.ContainerId	= OnDemandContainerId,
				.Chunks			= { UnchangedExport, NewExport }
			}});

		TIoStatusOr<FOnDemandTocPatchResult> MaybeResult = PatchTestToc(OnDemandTocPath, PatchedOnDemandTocPath, { { UTocPath, PatchedUTocPath } });
		REQUIRE(MaybeResult.IsOk());
		CHECK(MaybeResult.ValueOrDie().PatchedChunkCount == 1);
		CHECK(MaybeResult.ValueOrDie().DeletedChunkCount == 0);

		const TArray<FTestReadContainer> Containers = ReadTestOnDemandToc(PatchedOnDemandTocPath);
		REQUIRE(Containers.Num() == 1);
		CHECK(ContainsExactly(Containers[0].ChunkIds, { NewExport.ChunkId }));

		CHECK(IFileManager::Get().FileExists(*PatchedUTocPath) == false);
		CHECK(IFileManager::Get().FileExists(*FPaths::ChangeExtension(PatchedUTocPath, TEXT(".ucas"))) == false);
	}

	SECTION("MovesOriginalToBackup")
	{
		const FTestChunk UnchangedExport	= MakeTestChunk(1, EIoChunkType::ExportBundleData, 1);
		const FTestChunk ChangedOldExport	= MakeTestChunk(2, EIoChunkType::ExportBundleData, 2);
		const FTestChunk ChangedNewExport	= MakeTestChunk(2, EIoChunkType::ExportBundleData, 20);

		WriteTestContainer(UTocPath, ContainerId, { UnchangedExport, ChangedOldExport });
		WriteTestOnDemandToc(OnDemandTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("plugin"),
				.ContainerId	= OnDemandContainerId,
				.Chunks			= { UnchangedExport, ChangedNewExport }
			}});

		TIoStatusOr<FOnDemandTocPatchResult> MaybeResult = PatchTestToc(OnDemandTocPath, PatchedOnDemandTocPath, { { UTocPath, PatchedUTocPath } },
			FOnDemandTocPatchOptions{ .bKeepBackup = true });
		REQUIRE(MaybeResult.IsOk());

		CHECK(IFileManager::Get().FileExists(*OnDemandTocPath) == false);
		REQUIRE(IFileManager::Get().FileExists(*BackupTocPath));
		REQUIRE(IFileManager::Get().FileExists(*PatchedOnDemandTocPath));

		const TArray<FTestReadContainer> BackupContainers = ReadTestOnDemandToc(BackupTocPath);
		REQUIRE(BackupContainers.Num() == 1);
		CHECK(ContainsExactly(BackupContainers[0].ChunkIds, { UnchangedExport.ChunkId, ChangedNewExport.ChunkId }));

		CHECK(VerifyPatchedOnDemandContainerToc(*PatchedOnDemandTocPath, *BackupTocPath).IsOk());
	}

	SECTION("WritesPatchInfo")
	{
		const FString PatchInfoPath = FPaths::Combine(TempDir.GetPath(), TEXT("builtinpatch.upatchinfo"));

		const FTestChunk UnchangedExport	= MakeTestChunk(1, EIoChunkType::ExportBundleData, 1);
		const FTestChunk ChangedOldExport	= MakeTestChunk(2, EIoChunkType::ExportBundleData, 2);
		const FTestChunk ChangedNewExport	= MakeTestChunk(2, EIoChunkType::ExportBundleData, 20);

		WriteTestContainer(UTocPath, ContainerId, { UnchangedExport, ChangedOldExport });
		WriteTestOnDemandToc(OnDemandTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("plugin"),
				.ContainerId	= OnDemandContainerId,
				.Chunks			= { UnchangedExport, ChangedNewExport }
			}});

		const FOnDemandTocPatchInput Input
		{
			.OnDemandToc	= { .InputPath = OnDemandTocPath, .OutputPath = PatchedOnDemandTocPath },
			.UTocs			= { { UTocPath, PatchedUTocPath } }
		};
		REQUIRE(PatchOnDemandContainerTocs(MakeArrayView(&Input, 1), FOnDemandTocPatchOptions{ .bKeepBackup = true, .PatchInfoPath = PatchInfoPath }).IsOk());

		TIoStatusOr<FOnDemandPatchInfo> MaybePatchInfo = FOnDemandPatchInfo::Load(PatchInfoPath);
		REQUIRE(MaybePatchInfo.IsOk());
		const FOnDemandPatchInfo PatchInfo = MaybePatchInfo.ConsumeValueOrDie();
		REQUIRE(PatchInfo.OnDemandTocs.Num() == 1);
		CHECK(PatchInfo.OnDemandTocs[0].RelPath == TEXT("plugin.uondemandtoc"));
		CHECK(PatchInfo.BuiltInUTocs.Num() == 1);
		CHECK(PatchInfo.PatchedUTocs.Num() == 1);
		CHECK(PatchInfo.Verify(PatchInfoPath, MakeArrayView(&Input, 1)).IsOk());

		REQUIRE(FFileHelper::SaveArrayToFile(TArray<uint8>(), *FPaths::ChangeExtension(PatchedUTocPath, TEXT(".ucas"))));
		CHECK(PatchInfo.Verify(PatchInfoPath, MakeArrayView(&Input, 1)).IsOk() == false);

		FIoStoreTocResource PatchedToc;
		CHECK(FIoStoreTocResource::Read(*PatchedUTocPath, EIoStoreTocReadOptions::ReadAll, PatchedToc).IsOk() == false);
	}

	SECTION("RejectsPatchInfoWithoutBackup")
	{
		const FOnDemandTocPatchInput Input
		{
			.OnDemandToc	= { .InputPath = OnDemandTocPath, .OutputPath = PatchedOnDemandTocPath },
			.UTocs			= { { UTocPath, PatchedUTocPath } }
		};
		const FOnDemandTocPatchOptions Options{ .PatchInfoPath = FPaths::Combine(TempDir.GetPath(), TEXT("builtinpatch.upatchinfo")) };
		CHECK(PatchOnDemandContainerTocs(MakeArrayView(&Input, 1), Options).IsOk() == false);
	}

	SECTION("PatchesAgainstAllContainers")
	{
		const FString			OtherUTocPath			= FPaths::Combine(TempDir.GetPath(), TEXT("pakchunkTestondemand-high.utoc"));
		const FString			PatchedOtherUTocPath	= FPaths::Combine(TempDir.GetPath(), TEXT("builtinpatch_pakchunkTestondemand-high_p.utoc"));
		const FString			UnusedUTocPath			= FPaths::Combine(TempDir.GetPath(), TEXT("pakchunkTestondemand-epic.utoc"));
		const FString			PatchedUnusedUTocPath	= FPaths::Combine(TempDir.GetPath(), TEXT("builtinpatch_pakchunkTestondemand-epic_p.utoc"));
		const FIoContainerId	OtherContainerId		= FIoContainerId::FromName(TEXT("pakchunkTestondemand-high"));
		const FIoContainerId	UnusedContainerId		= FIoContainerId::FromName(TEXT("pakchunkTestondemand-epic"));

		const FTestChunk UnchangedBulk		= MakeTestChunk(1, EIoChunkType::BulkData, 1);
		const FTestChunk UnchangedOtherBulk	= MakeTestChunk(2, EIoChunkType::BulkData, 2);
		const FTestChunk ChangedOldBulk		= MakeTestChunk(3, EIoChunkType::BulkData, 3);
		const FTestChunk ChangedNewBulk		= MakeTestChunk(3, EIoChunkType::BulkData, 30);
		const FTestChunk ChangedOldOther	= MakeTestChunk(4, EIoChunkType::BulkData, 4);
		const FTestChunk ChangedNewOther	= MakeTestChunk(4, EIoChunkType::BulkData, 40);
		const FTestChunk UnrelatedBulk		= MakeTestChunk(9, EIoChunkType::BulkData, 9);

		WriteTestContainer(UTocPath, ContainerId, { UnchangedBulk, ChangedOldBulk });
		WriteTestContainer(OtherUTocPath, OtherContainerId, { UnchangedOtherBulk, ChangedOldOther });
		WriteTestContainer(UnusedUTocPath, UnusedContainerId, { UnrelatedBulk });
		WriteTestOnDemandToc(OnDemandTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("pluginondemand"),
				.ContainerId	= FIoContainerId::FromName(TEXT("pluginondemand")),
				.Chunks			= { UnchangedBulk, UnchangedOtherBulk, ChangedNewBulk, ChangedNewOther }
			}});

		TIoStatusOr<FOnDemandTocPatchResult> MaybeResult = PatchTestToc(OnDemandTocPath, PatchedOnDemandTocPath,
			{ { UTocPath, PatchedUTocPath }, { OtherUTocPath, PatchedOtherUTocPath }, { UnusedUTocPath, PatchedUnusedUTocPath } });
		REQUIRE(MaybeResult.IsOk());
		CHECK(MaybeResult.ValueOrDie().OriginalChunkCount == 4);
		CHECK(MaybeResult.ValueOrDie().PatchedChunkCount == 2);
		CHECK(MaybeResult.ValueOrDie().DeletedChunkCount == 2);

		const TArray<FTestReadContainer> Containers = ReadTestOnDemandToc(PatchedOnDemandTocPath);
		REQUIRE(Containers.Num() == 1);
		CHECK(ContainsExactly(Containers[0].ChunkIds, { ChangedNewBulk.ChunkId, ChangedNewOther.ChunkId }));

		FIoStoreTocResource PatchedToc;
		REQUIRE(FIoStoreTocResource::Read(*PatchedUTocPath, EIoStoreTocReadOptions::ReadAll, PatchedToc).IsOk());
		CHECK(PatchedToc.Header.ContainerId == ContainerId);
		CHECK(ContainsExactly(PatchedToc.ChunkIds, { ChangedOldBulk.ChunkId }));

		FIoStoreTocResource PatchedOtherToc;
		REQUIRE(FIoStoreTocResource::Read(*PatchedOtherUTocPath, EIoStoreTocReadOptions::ReadAll, PatchedOtherToc).IsOk());
		CHECK(PatchedOtherToc.Header.ContainerId == OtherContainerId);
		CHECK(ContainsExactly(PatchedOtherToc.ChunkIds, { ChangedOldOther.ChunkId }));

		CHECK(IFileManager::Get().FileExists(*PatchedUnusedUTocPath) == false);
	}

	SECTION("PatchesTocsSharingContainers")
	{
		const FString			StreamingTocPath			= FPaths::Combine(TempDir.GetPath(), TEXT("pluginondemand.uondemandtoc"));
		const FString			PatchedStreamingTocPath		= FPaths::Combine(TempDir.GetPath(), TEXT("pluginondemand_p.uondemandtoc"));
		const FString			OnDemandUTocPath			= FPaths::Combine(TempDir.GetPath(), TEXT("pakchunkTestondemand-high.utoc"));
		const FString			PatchedOnDemandUTocPath		= FPaths::Combine(TempDir.GetPath(), TEXT("builtinpatch_pakchunkTestondemand-high_p.utoc"));
		const FIoContainerId	HighContainerId				= FIoContainerId::FromName(TEXT("pakchunkTestondemand-high"));

		const FTestChunk OldExport		= MakeTestChunk(1, EIoChunkType::ExportBundleData, 1);
		const FTestChunk NewExport		= MakeTestChunk(1, EIoChunkType::ExportBundleData, 10);
		const FTestChunk OldBulk		= MakeTestChunk(1, EIoChunkType::BulkData, 2);
		const FTestChunk NewBulk		= MakeTestChunk(1, EIoChunkType::BulkData, 20);
		const FTestChunk UnchangedBulk	= MakeTestChunk(2, EIoChunkType::BulkData, 3);
		const FTestChunk OldHighBulk	= MakeTestChunk(3, EIoChunkType::BulkData, 4);
		const FTestChunk NewHighBulk	= MakeTestChunk(3, EIoChunkType::BulkData, 40);

		WriteTestContainer(UTocPath, ContainerId, { OldExport, OldBulk, UnchangedBulk });
		WriteTestContainer(OnDemandUTocPath, HighContainerId, { OldHighBulk });
		WriteTestOnDemandToc(OnDemandTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("plugin"),
				.ContainerId	= OnDemandContainerId,
				.Chunks			= { NewExport }
			}});
		WriteTestOnDemandToc(StreamingTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("pluginondemand"),
				.ContainerId	= FIoContainerId::FromName(TEXT("pluginondemand")),
				.Chunks			= { NewBulk, UnchangedBulk, NewHighBulk }
			}});

		const FOnDemandTocPatchInput Inputs[] =
		{
			FOnDemandTocPatchInput
			{
				.OnDemandToc	= { .InputPath = OnDemandTocPath, .OutputPath = PatchedOnDemandTocPath },
				.UTocs			= { { UTocPath, PatchedUTocPath } }
			},
			FOnDemandTocPatchInput
			{
				.OnDemandToc	= { .InputPath = StreamingTocPath, .OutputPath = PatchedStreamingTocPath },
				.UTocs			= { { UTocPath, PatchedUTocPath }, { OnDemandUTocPath, PatchedOnDemandUTocPath } }
			}
		};

		TIoStatusOr<TArray<FOnDemandTocPatchResult>> MaybeResults = PatchOnDemandContainerTocs(Inputs, FOnDemandTocPatchOptions{ .bKeepBackup = true });
		REQUIRE(MaybeResults.IsOk());
		REQUIRE(MaybeResults.ValueOrDie().Num() == 2);
		CHECK(MaybeResults.ValueOrDie()[0].PatchedChunkCount == 1);
		CHECK(MaybeResults.ValueOrDie()[0].DeletedChunkCount == 1);
		CHECK(MaybeResults.ValueOrDie()[1].OriginalChunkCount == 3);
		CHECK(MaybeResults.ValueOrDie()[1].PatchedChunkCount == 2);
		CHECK(MaybeResults.ValueOrDie()[1].DeletedChunkCount == 2);

		const TArray<FTestReadContainer> PluginContainers = ReadTestOnDemandToc(PatchedOnDemandTocPath);
		REQUIRE(PluginContainers.Num() == 1);
		CHECK(ContainsExactly(PluginContainers[0].ChunkIds, { NewExport.ChunkId }));

		const TArray<FTestReadContainer> StreamingContainers = ReadTestOnDemandToc(PatchedStreamingTocPath);
		REQUIRE(StreamingContainers.Num() == 1);
		CHECK(ContainsExactly(StreamingContainers[0].ChunkIds, { NewBulk.ChunkId, NewHighBulk.ChunkId }));

		FIoStoreTocResource PatchedToc;
		REQUIRE(FIoStoreTocResource::Read(*PatchedUTocPath, EIoStoreTocReadOptions::ReadAll, PatchedToc).IsOk());
		CHECK(ContainsExactly(PatchedToc.ChunkIds, { OldExport.ChunkId, OldBulk.ChunkId }));

		FIoStoreTocResource PatchedOnDemandToc;
		REQUIRE(FIoStoreTocResource::Read(*PatchedOnDemandUTocPath, EIoStoreTocReadOptions::ReadAll, PatchedOnDemandToc).IsOk());
		CHECK(ContainsExactly(PatchedOnDemandToc.ChunkIds, { OldHighBulk.ChunkId }));

		CHECK(IFileManager::Get().FileExists(*OnDemandTocPath) == false);
		CHECK(IFileManager::Get().FileExists(*StreamingTocPath) == false);
		CHECK(IFileManager::Get().FileExists(*FPaths::ChangeExtension(StreamingTocPath, TEXT(".ubackup"))));
	}

	SECTION("KeepsChunksThatDifferInAnyContainer")
	{
		const FString			OtherUTocPath			= FPaths::Combine(TempDir.GetPath(), TEXT("pakchunkTestondemand-high.utoc"));
		const FString			PatchedOtherUTocPath	= FPaths::Combine(TempDir.GetPath(), TEXT("builtinpatch_pakchunkTestondemand-high_p.utoc"));
		const FIoContainerId	OtherContainerId		= FIoContainerId::FromName(TEXT("pakchunkTestondemand-high"));

		const FTestChunk Bulk		= MakeTestChunk(1, EIoChunkType::BulkData, 1);
		const FTestChunk OtherBulk	= MakeTestChunk(1, EIoChunkType::BulkData, 10);

		WriteTestContainer(UTocPath, ContainerId, { OtherBulk });
		WriteTestContainer(OtherUTocPath, OtherContainerId, { Bulk });
		WriteTestOnDemandToc(OnDemandTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("pluginondemand"),
				.ContainerId	= FIoContainerId::FromName(TEXT("pluginondemand")),
				.Chunks			= { Bulk }
			}});

		TIoStatusOr<FOnDemandTocPatchResult> MaybeResult = PatchTestToc(OnDemandTocPath, PatchedOnDemandTocPath,
			{ { UTocPath, PatchedUTocPath }, { OtherUTocPath, PatchedOtherUTocPath } });
		REQUIRE(MaybeResult.IsOk());
		CHECK(MaybeResult.ValueOrDie().PatchedChunkCount == 1);
		CHECK(MaybeResult.ValueOrDie().DeletedChunkCount == 2);

		const TArray<FTestReadContainer> Containers = ReadTestOnDemandToc(PatchedOnDemandTocPath);
		REQUIRE(Containers.Num() == 1);
		CHECK(ContainsExactly(Containers[0].ChunkIds, { Bulk.ChunkId }));
		CHECK(IFileManager::Get().FileExists(*PatchedUTocPath));
		CHECK(IFileManager::Get().FileExists(*PatchedOtherUTocPath));
	}

	SECTION("RejectsConflictingPatchedUTocPaths")
	{
		const FOnDemandTocPatchInput Inputs[] =
		{
			FOnDemandTocPatchInput
			{
				.OnDemandToc	= { .InputPath = OnDemandTocPath, .OutputPath = PatchedOnDemandTocPath },
				.UTocs			= { { UTocPath, PatchedUTocPath } }
			},
			FOnDemandTocPatchInput
			{
				.OnDemandToc	= { .InputPath = BackupTocPath, .OutputPath = PatchedOnDemandTocPath + TEXT(".other") },
				.UTocs			= { { UTocPath, PatchedUTocPath + TEXT(".other") } }
			}
		};
		CHECK(PatchOnDemandContainerTocs(Inputs).IsOk() == false);
	}

	SECTION("RejectsMissingUTocs")
	{
		CHECK(PatchTestToc(OnDemandTocPath, PatchedOnDemandTocPath, {}).IsOk() == false);
	}

	SECTION("RejectsPatchingInPlace")
	{
		const FTestChunk UnchangedExport = MakeTestChunk(1, EIoChunkType::ExportBundleData, 1);

		WriteTestContainer(UTocPath, ContainerId, { UnchangedExport });
		WriteTestOnDemandToc(OnDemandTocPath,
			{ FTestOnDemandContainer
			{
				.Name			= TEXT("plugin"),
				.ContainerId	= OnDemandContainerId,
				.Chunks			= { UnchangedExport }
			}});

		CHECK(PatchTestToc(OnDemandTocPath, OnDemandTocPath, { { UTocPath, PatchedUTocPath } }).IsOk() == false);
	}
}

#endif // WITH_IOSTORE_ONDEMAND_TESTS

} // namespace UE::IoStore
