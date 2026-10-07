// Copyright Epic Games, Inc. All Rights Reserved.

#include "IO/OnDemandPatch.h"

#include "HAL/FileManager.h"
#include "IO/IoStore.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::IoStore
{

TIoStatusOr<FOnDemandTocPatchResult> PatchOnDemandContainerToc(
	const TCHAR* OnDemandTocPath,
	const TCHAR* UTocPath,
	const TCHAR* PatchedUTocPath,
	const FOnDemandTocPatchOptions& Options)
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V2;

	TRACE_CPUPROFILER_EVENT_SCOPE(PatchOnDemandContainerToc);

	TMap<FIoChunkId, FIoHash> ExistingHashByChunkId;
	if (TIoStatusOr<FHashContainerChunksResult> Status = HashIoContainerChunks(UTocPath); Status.IsOk())
	{
		ExistingHashByChunkId = Status.ConsumeValueOrDie().HashByChunkId;
	}
	else
	{
		return Status.Status();
	}

	FIoStoreTocResource PatchedToc;
	if (FIoStatus Status = FIoStoreTocResource::Read(UTocPath, EIoStoreTocReadOptions::ReadAll, PatchedToc); !Status.IsOk())
	{
		return Status;
	}

	FOnDemandTocPatchResult	Result;
	FOnDemandTocPatchWriter	Writer;
	TSet<FIoChunkId>		RemainingChunkIds;
	bool					bFoundContainer = false;
	{
		TIoStatusOr<FOnDemandTocReader> ReaderResult = FOnDemandTocReader::Read(OnDemandTocPath);
		if (!ReaderResult.IsOk())
		{
			return ReaderResult.Status();
		}
		const FOnDemandTocReader Reader = ReaderResult.ConsumeValueOrDie();

		Writer.Begin(Reader);
		for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
		{
			FOnDemandTocStorage Storage;
			TIoStatusOr<FOnDemandContainerTocView> ViewResult = Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None);
			if (!ViewResult.IsOk())
			{
				return ViewResult.Status();
			}
			const FOnDemandContainerTocView ContainerToc = ViewResult.ConsumeValueOrDie();
			const bool bIsPatchedContainer = ContainerEntry.ContainerId == PatchedToc.Header.ContainerId;
			bFoundContainer |= bIsPatchedContainer;

			Writer.BeginContainer(ContainerEntry, ContainerToc);
			for (int32 Index = 0; Index < ContainerToc.ChunkIds.Num(); ++Index)
			{
				const FOnDemandChunkEntry& ChunkEntry = ContainerToc.ChunkEntries[Index];
				if (bIsPatchedContainer)
				{
					++Result.ChunkCount;
				}

				if (const FIoHash* ExistingHash = bIsPatchedContainer ? ExistingHashByChunkId.Find(ContainerToc.ChunkIds[Index]) : nullptr;
					ExistingHash != nullptr && FOnDemandChunkHash::From(*ExistingHash) == ChunkEntry.Hash)
				{
					++Result.RemovedChunkCount;
					Result.RemovedEncodedBytes += ChunkEntry.EncodedSize;
					continue;
				}

				TConstArrayView<uint32>			BlockSizes;
				TConstArrayView<FIoBlockHash>	BlockHashes;
				if (const uint32 BlockOffset = ChunkEntry.BlockInfo.Offset(); BlockOffset != ~uint32(0))
				{
					const uint32 BlockCount = ChunkEntry.BlockInfo.Count();
					if (uint64(BlockOffset) + BlockCount > uint64(ContainerToc.BlockSizes.Num()))
					{
						return FIoStatusBuilder(EIoErrorCode::CorruptToc)
							<< TEXT("Invalid block range for chunk '") << LexToString(ContainerToc.ChunkIds[Index])
							<< TEXT("' in '") << OnDemandTocPath << TEXT("'");
					}

					BlockSizes	= ContainerToc.BlockSizes.Slice(BlockOffset, BlockCount);
					BlockHashes	= ContainerToc.BlockHashes.Slice(BlockOffset, BlockCount);
				}

				Writer.AddChunkEntry(ContainerToc.ChunkIds[Index], ChunkEntry, BlockSizes, BlockHashes);
				if (bIsPatchedContainer)
				{
					RemainingChunkIds.Add(ContainerToc.ChunkIds[Index]);
					++Result.RemainingChunkCount;
				}
			}
			Writer.EndContainer();
		}
	}

	if (!bFoundContainer)
	{
		return FIoStatusBuilder(EIoErrorCode::NotFound)
			<< TEXT("No container in '") << OnDemandTocPath << TEXT("' matches container ID ")
			<< LexToString(PatchedToc.Header.ContainerId) << TEXT(" of '") << UTocPath << TEXT("'");
	}

	{
		if (PatchedToc.PatchFlags.IsEmpty())
		{
			PatchedToc.PatchFlags.SetNumZeroed(PatchedToc.ChunkIds.Num());
		}

		for (int32 Index = 0; Index < PatchedToc.ChunkIds.Num(); ++Index)
		{
			if (RemainingChunkIds.Contains(PatchedToc.ChunkIds[Index]))
			{
				EnumAddFlags(PatchedToc.PatchFlags[Index], EIoStoreTocPatchFlags::Deleted);
				++Result.DeletedChunkCount;
			}
		}

		FIoContainerSettings ContainerSettings;
		ContainerSettings.ContainerId		= PatchedToc.Header.ContainerId;
		ContainerSettings.ContainerFlags	= PatchedToc.Header.ContainerFlags | EIoContainerFlags::Patch;
		ContainerSettings.EncryptionKeyGuid	= PatchedToc.Header.EncryptionKeyGuid;
		ContainerSettings.EncryptionMethod	= PatchedToc.Header.EncryptionMethod;
		ContainerSettings.SigningKey		= InvalidRSAKeyHandle;

		if (ContainerSettings.IsSigned())
		{
			if (Options.bSkipSigning)
			{
				EnumRemoveFlags(ContainerSettings.ContainerFlags, EIoContainerFlags::Signed);
				PatchedToc.ChunkBlockSignatures.Empty();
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

		const uint32 CompressionBlockSize	= PatchedToc.Header.CompressionBlockSize;
		const uint64 PartitionSize			= PatchedToc.Header.PartitionSize;
		if (TIoStatusOr<uint64> WriteResult = FIoStoreTocResource::Write(PatchedUTocPath, PatchedToc, CompressionBlockSize, PartitionSize, ContainerSettings); !WriteResult.IsOk())
		{
			return WriteResult.Status();
		}

		if (Options.bWriteEmptyContainerFile)
		{
			const FString UCasPath = FPaths::ChangeExtension(PatchedUTocPath, TEXT(".ucas"));
			if (!FFileHelper::SaveArrayToFile(TArray<uint8>(), *UCasPath))
			{
				return FIoStatusBuilder(EIoErrorCode::WriteError) << TEXT("Failed to write '") << UCasPath << TEXT("'");
			}
		}
	}

	if (Options.bKeepBackup)
	{
		const FString BackupPath = FPaths::ChangeExtension(OnDemandTocPath, TEXT(".ubackup"));
		if (IFileManager::Get().Copy(*BackupPath, OnDemandTocPath, true, true) != COPY_OK)
		{
			return FIoStatusBuilder(EIoErrorCode::WriteError)
				<< TEXT("Failed to copy '") << OnDemandTocPath << TEXT("' to '") << BackupPath << TEXT("'");
		}
	}

	const FString TempOnDemandTocPath = FString(OnDemandTocPath) + TEXT(".tmp");
	if (TIoStatusOr<uint64> WriteResult = Writer.Write(TempOnDemandTocPath); !WriteResult.IsOk())
	{
		IFileManager::Get().Delete(*TempOnDemandTocPath);
		return WriteResult.Status();
	}

	if (!IFileManager::Get().Move(OnDemandTocPath, *TempOnDemandTocPath, true, true))
	{
		IFileManager::Get().Delete(*TempOnDemandTocPath);
		return FIoStatusBuilder(EIoErrorCode::WriteError)
			<< TEXT("Failed to move '") << TempOnDemandTocPath << TEXT("' to '") << OnDemandTocPath << TEXT("'");
	}

	return Result;
}

} // namespace UE::IoStore
