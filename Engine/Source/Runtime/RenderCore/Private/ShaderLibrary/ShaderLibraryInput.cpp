// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderLibrary/ShaderLibraryInput.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#include "ShaderCodeArchive.h"
#include "ShaderCodeLibrary.h"

namespace
{
class FOrdinaryShaderLibraryInput final : public IShaderLibraryInput
{
public:
	FOrdinaryShaderLibraryInput(FString InFilePath, FSerializedShaderArchive&& InMetadata, uint64 InCodeOffset, FSharedBuffer InWholeFile)
		: FilePath(MoveTemp(InFilePath))
		, Metadata(MoveTemp(InMetadata))
		, CodeOffset(InCodeOffset)
		, WholeFile(MoveTemp(InWholeFile))
	{
	}

	virtual const FSerializedShaderArchive& GetMetadata() const override { return Metadata; }

	virtual bool ReadShaderCode(TConstArrayView<int32> ShaderIndices, TArray<FSharedBuffer>& OutCode, FString& OutError) override
	{
		OutCode.Reset();
		OutError.Reset();
		OutCode.SetNum(ShaderIndices.Num());
		if (ShaderIndices.IsEmpty())
		{
			return true;
		}
		const TArrayView<const FShaderCodeEntry> Entries = Metadata.GetShaderEntries();
		for (int32 Index : ShaderIndices)
		{
			if (!Entries.IsValidIndex(Index))
			{
				OutError = FString::Printf(TEXT("Invalid shader index %d in %s"), Index, *FilePath);
				return false;
			}
		}
		if (WholeFile)
		{
			for (int32 RequestIndex = 0; RequestIndex < ShaderIndices.Num(); ++RequestIndex)
			{
				const FShaderCodeEntry& Entry = Entries[ShaderIndices[RequestIndex]];
				const uint64 Start = CodeOffset + Entry.Offset;
				if (Start < CodeOffset || Start > WholeFile.GetSize() || Entry.Size > WholeFile.GetSize() - Start)
				{
					OutError = FString::Printf(TEXT("Shader range outside %s"), *FilePath);
					return false;
				}
				OutCode[RequestIndex] = FSharedBuffer::MakeView(static_cast<const uint8*>(WholeFile.GetData()) + Start, Entry.Size, WholeFile);
			}
			return true;
		}

		TArray<int32> OrderedRequests;
		OrderedRequests.Reserve(ShaderIndices.Num());
		for (int32 RequestIndex = 0; RequestIndex < ShaderIndices.Num(); ++RequestIndex)
		{
			OrderedRequests.Add(RequestIndex);
		}
		OrderedRequests.Sort([&Entries, ShaderIndices](int32 A, int32 B)
		{
			return Entries[ShaderIndices[A]].Offset < Entries[ShaderIndices[B]].Offset;
		});
		TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileReader(*FilePath));
		if (!Ar)
		{
			OutError = FString::Printf(TEXT("Cannot open shader archive %s"), *FilePath);
			return false;
		}
		for (int32 RequestIndex : OrderedRequests)
		{
			const FShaderCodeEntry& Entry = Entries[ShaderIndices[RequestIndex]];
			const uint64 Start = CodeOffset + Entry.Offset;
			if (Start < CodeOffset || Start > static_cast<uint64>(Ar->TotalSize()) || Entry.Size > static_cast<uint64>(Ar->TotalSize()) - Start)
			{
				OutError = FString::Printf(TEXT("Shader range outside %s"), *FilePath);
				return false;
			}
			FUniqueBuffer Code = FUniqueBuffer::Alloc(Entry.Size);
			Ar->Seek(Start);
			Ar->Serialize(Code.GetData(), Entry.Size);
			if (Ar->IsError())
			{
				OutError = FString::Printf(TEXT("Cannot read shader code from %s"), *FilePath);
				return false;
			}
			OutCode[RequestIndex] = Code.MoveToShared();
		}
		return true;
	}

private:
	FString FilePath;
	FSerializedShaderArchive Metadata;
	uint64 CodeOffset;
	FSharedBuffer WholeFile;
};

TUniquePtr<IShaderLibraryInput> OpenOrdinaryInput(const FString& FilePath, bool bWholeFile, FString& OutError)
{
#if USE_MMAPPED_SHADERARCHIVE
	OutError = TEXT("Shader tool inputs require a non-memory-mapped archive build.");
	return nullptr;
#else
	OutError.Reset();
	FSharedBuffer WholeFile;
	TUniquePtr<FArchive> FileAr;
	if (bWholeFile)
	{
		FileAr.Reset(IFileManager::Get().CreateFileReader(*FilePath));
		if (!FileAr || FileAr->TotalSize() <= 0)
		{
			OutError = FString::Printf(TEXT("Cannot open shader archive %s"), *FilePath);
			return nullptr;
		}
		FUniqueBuffer Bytes = FUniqueBuffer::Alloc(FileAr->TotalSize());
		FileAr->Serialize(Bytes.GetData(), Bytes.GetSize());
		if (FileAr->IsError())
		{
			OutError = FString::Printf(TEXT("Cannot read shader archive %s"), *FilePath);
			return nullptr;
		}
		WholeFile = Bytes.MoveToShared();
		FileAr.Reset();
	}
	TUniquePtr<FMemoryReaderView> MemoryAr;
	FArchive* Ar = nullptr;
	if (WholeFile)
	{
		MemoryAr = MakeUnique<FMemoryReaderView>(FMemoryView(WholeFile.GetData(), WholeFile.GetSize()));
		Ar = MemoryAr.Get();
	}
	else
	{
		FileAr.Reset(IFileManager::Get().CreateFileReader(*FilePath));
		Ar = FileAr.Get();
	}
	if (!Ar)
	{
		OutError = FString::Printf(TEXT("Cannot open shader archive %s"), *FilePath);
		return nullptr;
	}
	FSerializedShaderArchive Metadata;
	if (!FSerializedShaderArchive::SerializeHeaderVersion(*Ar))
	{
		OutError = FString::Printf(TEXT("Shader archive version mismatch in %s"), *FilePath);
		return nullptr;
	}
	Metadata.Serialize(*Ar);
	if (Ar->IsError())
	{
		OutError = FString::Printf(TEXT("Malformed shader archive %s"), *FilePath);
		return nullptr;
	}
#if WITH_EDITORONLY_DATA
	if (!bWholeFile)
	{
		FString ArchiveName = FPaths::GetBaseFilename(FilePath);
		if (ArchiveName.RemoveFromStart(TEXT("ShaderArchive-")))
		{
			const FString AssetInfoPath = FPaths::Combine(FPaths::GetPath(FilePath),
				TEXT("ShaderAssetInfo-") + ArchiveName + TEXT(".assetinfo.json"));
			if (IFileManager::Get().FileExists(*AssetInfoPath) && !Metadata.LoadAssetInfo(AssetInfoPath))
			{
				UE_LOGF(LogShaderLibrary, Warning, "Cannot load shader asset info %ls", *AssetInfoPath);
			}
		}
	}
#endif
	return MakeUnique<FOrdinaryShaderLibraryInput>(FilePath, MoveTemp(Metadata), static_cast<uint64>(Ar->Tell()), MoveTemp(WholeFile));
#endif
}
}

TUniquePtr<IShaderLibraryInput> OpenOrdinaryShaderLibraryInput(const FString& FilePath, FString& OutError)
{
	return OpenOrdinaryInput(FilePath, false, OutError);
}

TUniquePtr<IShaderLibraryInput> OpenOrdinaryShaderLibraryInputWhole(const FString& FilePath, FString& OutError)
{
	return OpenOrdinaryInput(FilePath, true, OutError);
}
