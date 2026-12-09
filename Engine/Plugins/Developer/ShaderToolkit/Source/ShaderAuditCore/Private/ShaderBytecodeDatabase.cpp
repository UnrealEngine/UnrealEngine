// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderBytecodeDatabase.h"
#include "ShaderLibrary/ShaderLibraryInput.h"
#include "ShaderCodeArchive.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogShaderBytecodeDatabase, Log, All);

FShaderBytecodeDatabase::FShaderBytecodeDatabase() = default;
FShaderBytecodeDatabase::~FShaderBytecodeDatabase() = default;

int32 FShaderBytecodeDatabase::ImportDirectory(const FString& DirectoryPath)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderBytecodeDatabase::ImportDirectory);

	TArray<FString> FoundFiles;
	IFileManager::Get().FindFiles(FoundFiles, *DirectoryPath, TEXT(".ushaderbytecode"));

	if (FoundFiles.Num() == 0)
	{
		UE_LOGF(LogShaderBytecodeDatabase, Warning, "No .ushaderbytecode files found in: %ls", *DirectoryPath);
		return 0;
	}

	int32 FilesLoaded = 0;
	for (const FString& Filename : FoundFiles)
	{
		const FString FullPath = FPaths::Combine(DirectoryPath, Filename);
		const int32 NewShaders = ImportShaderArchive(FullPath);
		if (NewShaders >= 0)
		{
			++FilesLoaded;
		}
	}

	UE_LOGF(LogShaderBytecodeDatabase, Log, "Imported %d / %d archive files from %ls. Total unique shaders: %d",
		FilesLoaded, FoundFiles.Num(), *DirectoryPath, Entries.Num());

	return FilesLoaded;
}

int32 FShaderBytecodeDatabase::ImportShaderArchive(const FString& FilePath)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderBytecodeDatabase::ImportShaderArchive);
	FString Error;
	TUniquePtr<IShaderLibraryInput> Input = OpenOrdinaryShaderLibraryInput(FilePath, Error);
	if (!Input)
	{
		UE_LOGF(LogShaderBytecodeDatabase, Error, "Cannot import %ls: %ls", *FilePath, *Error);
		return -1;
	}
	const int32 NewCount = ImportShaderInput(MoveTemp(Input), FilePath);
	if (NewCount >= 0)
	{
		Archives.Last().FilePath = FilePath;
	}
	return NewCount;
}

int32 FShaderBytecodeDatabase::ImportShaderInput(TUniquePtr<IShaderLibraryInput> Input, const FString& SourceName)
{
	if (!Input || Archives.Num() >= MAX_uint16)
	{
		UE_LOGF(LogShaderBytecodeDatabase, Error, "Invalid shader input or too many archives (max %d)", (int32)MAX_uint16);
		return -1;
	}
	const FSerializedShaderArchive& Metadata = Input->GetMetadata();
	const TConstArrayView<FShaderHash> Hashes = Metadata.GetShaderHashes();
	const TConstArrayView<FShaderCodeEntry> CodeEntries = Metadata.GetShaderEntries();
	if (Hashes.Num() != CodeEntries.Num())
	{
		UE_LOGF(LogShaderBytecodeDatabase, Warning, "Mismatched hash/entry count in '%ls' (%d vs %d)",
			*SourceName, Hashes.Num(), CodeEntries.Num());
		return -1;
	}

	const uint16 ArchiveIndex = static_cast<uint16>(Archives.Num());
	FShaderArchiveSource& Source = Archives.AddDefaulted_GetRef();
	Source.DisplayName = SourceName;
	Source.Metadata = &Metadata;
	Inputs.Add(MoveTemp(Input));

	int32 NewCount = 0;
	for (int32 Index = 0; Index < Hashes.Num(); ++Index)
	{
		const FShaderHash& Hash = Hashes[Index];
		const FShaderCodeEntry& Entry = CodeEntries[Index];
		if (FShaderBytecodeInfo* Existing = Entries.Find(Hash))
		{
			++Existing->ArchiveCount;
		}
		else
		{
			FEntry& Info = Entries.Add(Hash);
			Info.CompressedSize = Entry.Size;
			Info.UncompressedSize = Entry.GetUncompressedSize();
			Info.Frequency = Entry.GetFrequency();
			Info.ArchiveIndex = ArchiveIndex;
			Info.ShaderIndex = Index;
			++NewCount;
		}
	}
	UE_LOGF(LogShaderBytecodeDatabase, Log, "Imported %ls: %d shaders (%d new).",
		*SourceName, Hashes.Num(), NewCount);
	return NewCount;
}

const FShaderBytecodeInfo* FShaderBytecodeDatabase::Find(const FShaderHash& Hash) const
{
	return Entries.Find(Hash);
}

void FShaderBytecodeDatabase::Reset()
{
	Entries.Empty();
	Archives.Empty();
	Inputs.Empty();
}

int32 FShaderBytecodeDatabase::ReadCompressedBlobs(TConstArrayView<FShaderHash> WantedHashes, TMap<FShaderHash, FSharedBuffer>& OutBlobs, std::atomic<int32>* OutArchivesDone) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderBytecodeDatabase::ReadCompressedBlobs);
	TArray<TArray<TPair<int32, FShaderHash>>> Requests;
	Requests.SetNum(Inputs.Num());
	TSet<FShaderHash> WantedSet;
	if (!WantedHashes.IsEmpty())
	{
		WantedSet.Reserve(WantedHashes.Num());
		for (const FShaderHash& Hash : WantedHashes)
		{
			if (const FEntry* Info = Entries.Find(Hash))
			{
				bool bAlreadyRequested = false;
				WantedSet.Add(Hash, &bAlreadyRequested);
				if (!bAlreadyRequested)
				{
					Requests[Info->ArchiveIndex].Emplace(Info->ShaderIndex, Hash);
				}
			}
		}
		if (WantedSet.IsEmpty())
		{
			return 0;
		}
	}
	else
	{
		for (const auto& Pair : Entries)
		{
			const FEntry& Info = Pair.Value;
			Requests[Info.ArchiveIndex].Emplace(Info.ShaderIndex, Pair.Key);
		}
	}
	OutBlobs.Reserve(OutBlobs.Num() + (WantedHashes.IsEmpty() ? Entries.Num() : WantedSet.Num()));
	for (int32 ArchiveIndex = 0; ArchiveIndex < Requests.Num(); ++ArchiveIndex)
	{
		const TArray<TPair<int32, FShaderHash>>& Selected = Requests[ArchiveIndex];
		if (Selected.IsEmpty())
		{
			continue;
		}
		TArray<int32> Indices;
		Indices.Reserve(Selected.Num());
		for (const auto& Request : Selected)
		{
			Indices.Add(Request.Key);
		}
		TArray<FSharedBuffer> Code;
		FString Error;
		if (!Inputs[ArchiveIndex]->ReadShaderCode(Indices, Code, Error))
		{
			UE_LOGF(LogShaderBytecodeDatabase, Error, "Cannot read shader code from %ls: %ls",
				*Archives[ArchiveIndex].DisplayName, *Error);
		}
		for (int32 Index = 0; Index < Selected.Num(); ++Index)
		{
			const FSharedBuffer& Blob = Code[Index];
			if (!Blob)
			{
				OutBlobs.Remove(Selected[Index].Value);
				continue;
			}
			const FShaderBytecodeInfo& Info = Entries[Selected[Index].Value];
			if (Blob.GetSize() != Info.CompressedSize || Blob.GetSize() > MAX_int32)
			{
				UE_LOGF(LogShaderBytecodeDatabase, Error, "Invalid stored shader size in %ls", *Archives[ArchiveIndex].DisplayName);
				Code[Index] = FSharedBuffer();
				OutBlobs.Remove(Selected[Index].Value);
				continue;
			}
			OutBlobs.Add(Selected[Index].Value, MoveTemp(Code[Index]));
		}
		if (OutArchivesDone)
		{
			OutArchivesDone->fetch_add(1, std::memory_order_relaxed);
		}
	}
	return OutBlobs.Num();
}
