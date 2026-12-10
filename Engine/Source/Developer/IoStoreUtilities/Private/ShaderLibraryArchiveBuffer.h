// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CookedPackageStore.h"
#include "IoStoreUtilitiesCore.h"
#include "ShaderCodeArchive.h"
#include "HAL/FileManager.h"
#include "IO/IoStore.h"
#include "Serialization/LargeMemoryReader.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderLibrary/EditorShaderCodeArchive.h"
#include "ShaderLibrary/ShaderLibraryInput.h"

namespace UE::IoStore::Private
{

// Keeps flat storage for ordinary archives and per-index owned stored code for selected Stage inputs.
// Metadata and group conversion are shared between both representations.
class FSerializedShaderArchiveBuffer : public FSerializedShaderArchive
{
	// Pointer to the original target file. This can be re-assigned when the IoStore shader library is generated during packaging.
	const FContainerTargetFile* TargetFile = nullptr;
	FIoBuffer LibraryBuffer;
	int64 OffsetToShaderCode = 0;
	TArray<FSharedBuffer> PreparedShaderCode;
	bool bPreparedShaderCode = false;

public:
	// 8 GiB sanity ceiling on monolithic flat shader code; beyond this the build will LOG Error and drop shaders.
	static constexpr int64 MaxFlatShaderCodeSize = 8ll * 1024 * 1024 * 1024;

	bool LoadFromIoBuffer(FIoBuffer&& InBuffer)
	{
		PreparedShaderCode.Reset();
		bPreparedShaderCode = false;
		LibraryBuffer = MoveTemp(InBuffer);

		// Serialize shader archive header and store offset to start of shader code payload
		FLargeMemoryReader LibraryAr(LibraryBuffer.GetData(), LibraryBuffer.GetSize());
		if (!FSerializedShaderArchive::SerializeHeaderVersion(LibraryAr))
		{
			if (LibraryAr.IsError())
			{
				UE_LOGF(LogIoStore, Error, "Failed to serialize header version from ShaderCodeArchive. Archive is malformed.");
			}
			else
			{
				UE_LOGF(LogIoStore, Error, "Failed to serialize header version from ShaderCodeArchive. Serialization failure.");
			}
			return false;
		}
		LibraryAr << *this;
		OffsetToShaderCode = LibraryAr.Tell();

		return true;
	}

	// Selected Stage code stays in individual owning buffers; no flat archive body is constructed.
	bool LoadFromPreparedInput(IShaderLibraryInput& Input, const FContainerTargetFile* InTargetFile)
	{
		TargetFile = InTargetFile;
		static_cast<FSerializedShaderArchive&>(*this) = Input.GetMetadata();
		TArray<int32> Indices;
		Indices.Reserve(ShaderEntries.Num());
		for (int32 Index = 0; Index < ShaderEntries.Num(); ++Index)
		{
			Indices.Add(Index);
		}
		FString Error;
		if (!Input.ReadShaderCode(Indices, PreparedShaderCode, Error) || PreparedShaderCode.Num() != ShaderEntries.Num())
		{
			UE_LOGF(LogIoStore, Error, "Failed reading selected ShaderLibrary Stage: %ls", *Error);
			PreparedShaderCode.Reset();
			return false;
		}
		for (int32 Index = 0; Index < ShaderEntries.Num(); ++Index)
		{
			if (PreparedShaderCode[Index].GetSize() != ShaderEntries[Index].Size)
			{
				UE_LOGF(LogIoStore, Error, "Selected ShaderLibrary Stage shader %d has incorrect stored-code size", Index);
				PreparedShaderCode.Reset();
				return false;
			}
		}
		LibraryBuffer = FIoBuffer();
		OffsetToShaderCode = 0;
		bPreparedShaderCode = true;
		return true;
	}

	bool HasPreparedShaderCode() const { return bPreparedShaderCode; }
	TConstArrayView<FSharedBuffer> GetPreparedShaderCode() const { return PreparedShaderCode; }

	// Loads the shader library buffer either from package store or from local file.
	bool LoadFromTargetFile(const TCHAR* InFilename, const FContainerTargetFile* InTargetFile, FCookedPackageStore* PackageStore)
	{
		check(InTargetFile);
		TargetFile = InTargetFile;

		if (PackageStore && PackageStore->HasZenStoreClient() && InTargetFile->ChunkId.IsValid())
		{
			// Load serialized shaders from IoChunk with Id that was generated from an incremental cook.
			// We don't have to deal with generating this ChunkId here, it's just an opaque token that was assigned to the target file.
			TIoStatusOr<FIoBuffer> ReadChunkResult = PackageStore->ReadChunk(InTargetFile->ChunkId);
			if (!ReadChunkResult.IsOk())
			{
				UE_LOGF(LogIoStore, Error,
					"Missing shader code libary ChunkId. ChunkId = '%ls'. InFilename = '%ls'. IOStatus = '%ls'.",
					*LexToString(InTargetFile->ChunkId), InFilename ? InFilename : TEXT("<nullptr>"),
					*ReadChunkResult.Status().ToString());
				return false;
			}
			return LoadFromIoBuffer(ReadChunkResult.ConsumeValueOrDie());
		}
		else
		{
			// Load serialized shaders from local file.
			TUniquePtr<FArchive> LibraryAr(IFileManager::Get().CreateFileReader(InFilename));
			if (!LibraryAr)
			{
				UE_LOGF(LogIoStore, Error, "Missing shader code library file '%ls'.", InFilename);
				return false;
			}

			FIoBuffer IntermediateLibraryBuffer(LibraryAr->TotalSize());
			LibraryAr->Serialize(IntermediateLibraryBuffer.GetData(), IntermediateLibraryBuffer.GetSize());
			return LoadFromIoBuffer(MoveTemp(IntermediateLibraryBuffer));
		}
	}

#if WITH_EDITORONLY_DATA
	bool LoadFromEditorArchive(FEditorShaderCodeArchive& ShaderCodeArchive)
	{
		// Copy editor archive to this archive
		TArray64<uint8> FlatShaderCode;
		bool bRanOutOfRoom = false;
		constexpr int64 kNoShaderCountLimit = -1;
		ShaderCodeArchive.CopyToArchiveAndClear(*this, FlatShaderCode, bRanOutOfRoom, MaxFlatShaderCodeSize, kNoShaderCountLimit, ECookShaderLibrarySource::CurrentCook);
		if (bRanOutOfRoom)
		{
			return false;
		}

		// Write header
		FLargeMemoryWriter HeaderWriter;
		const bool bSerializeVersionSucceeded = FSerializedShaderArchive::SerializeHeaderVersion(HeaderWriter);
		check(bSerializeVersionSucceeded);
		HeaderWriter << *this;
		
		// Convert to flat IoBuffer
		LibraryBuffer = FIoBuffer(HeaderWriter.TotalSize() + FlatShaderCode.NumBytes());
		OffsetToShaderCode = HeaderWriter.TotalSize();

		FMemory::Memcpy(LibraryBuffer.GetData(), HeaderWriter.GetData(), HeaderWriter.TotalSize());
		FMemory::Memcpy(LibraryBuffer.GetData() + OffsetToShaderCode, FlatShaderCode.GetData(), FlatShaderCode.NumBytes());

		return true;
	}
#endif

#if WITH_EDITORONLY_DATA
	// A freshly filtered assignment has the same map/first-occurrence shader order as
	// CopyToArchiveAndClear. Set its logical flat offsets without allocating a flat body.
	bool LoadFromEditorArchiveReady(FEditorShaderCodeArchive& ShaderCodeArchive)
	{
		static_cast<FSerializedShaderArchive&>(*this) = ShaderCodeArchive.GetMetadata();
		PreparedShaderCode.Reset();
		PreparedShaderCode.Reserve(ShaderEntries.Num());
		int64 RunningOffset = 0;
		for (int32 Index = 0; Index < ShaderEntries.Num(); ++Index)
		{
			FSharedBuffer Code = ShaderCodeArchive.GetShaderCode(Index);
			if (Code.GetSize() != ShaderEntries[Index].Size ||
				RunningOffset + static_cast<int64>(Code.GetSize()) > MaxFlatShaderCodeSize)
			{
				PreparedShaderCode.Reset();
				return false;
			}
			ShaderEntries[Index].Offset = RunningOffset;
			RunningOffset += Code.GetSize();
			PreparedShaderCode.Add(MoveTemp(Code));
		}
		LibraryBuffer = FIoBuffer();
		OffsetToShaderCode = 0;
		bPreparedShaderCode = true;
		return true;
	}
#endif

	// Loads and decompresses the specified shader and appends it to the end of the output container.
	void DecompressShaderFromLibraryBuffer(int32 ShaderIndex, TArray<uint8>& OutDecompressedShader) const
	{
		const FShaderCodeEntry& Entry = ShaderEntries[ShaderIndex];
		const uint8* StoredCode = bPreparedShaderCode
			? static_cast<const uint8*>(PreparedShaderCode[ShaderIndex].GetData())
			: GetShaderCodeDataStart() + Entry.Offset;
		FSerializedShaderArchive::DecompressShaderEntryAndAppend(Entry, StoredCode, OutDecompressedShader);
	}

	// Returns a pointer to the start of shader code payload to read from.
	const uint8* GetShaderCodeDataStart() const
	{
		return LibraryBuffer.GetData() + OffsetToShaderCode;
	}

	int64 GetTotalShaderCodeSize() const
	{
		int64 Total = 0;
		for (const FShaderCodeEntry& Entry : ShaderEntries)
		{
			Total += Entry.GetUncompressedSize();
		}
		return Total;
	}

	void RebuildFromUncompressedShaders(const TConstArrayView<TArray<uint8>>& Shaders)
	{
		check(Shaders.Num() == ShaderEntries.Num());

		// Compute new offsets and total size
		int64 TotalShaderBytes = 0;
		for (int32 i = 0; i < Shaders.Num(); i++)
		{
			ShaderEntries[i].Size = Shaders[i].Num();
			ShaderEntries[i].SetUncompressedSize(Shaders[i].Num());
			ShaderEntries[i].Offset = TotalShaderBytes;
			TotalShaderBytes += Shaders[i].Num();
		}

		// Preserve selected input as independent ready buffers through dematerialization.
		if (bPreparedShaderCode)
		{
			PreparedShaderCode.Reset();
			PreparedShaderCode.Reserve(Shaders.Num());
			for (const TArray<uint8>& Shader : Shaders)
			{
				PreparedShaderCode.Add(FSharedBuffer::Clone(Shader.GetData(), Shader.Num()));
			}
			LibraryBuffer = FIoBuffer();
			OffsetToShaderCode = 0;
			return;
		}

		// Serialize header to compute its size for the ordinary flat archive only.
		TArray<uint8> HeaderData;
		{
			FMemoryWriter HeaderAr(HeaderData);
			Serialize(HeaderAr);
		}

		// Rebuild flat buffer: header + shader code
		const int64 NewBufferSize = HeaderData.Num() + TotalShaderBytes;
		FIoBuffer NewBuffer(NewBufferSize);
		uint8* Dest = NewBuffer.GetData();

		FMemory::Memcpy(Dest, HeaderData.GetData(), HeaderData.Num());
		Dest += HeaderData.Num();

		for (const TArray<uint8>& Shader : Shaders)
		{
			FMemory::Memcpy(Dest, Shader.GetData(), Shader.Num());
			Dest += Shader.Num();
		}

		LibraryBuffer = MoveTemp(NewBuffer);
		OffsetToShaderCode = HeaderData.Num();
	}

	TConstArrayView64<uint8> GetShaderCodeView() const
	{
		check(!bPreparedShaderCode);
		return TConstArrayView64<uint8>(GetShaderCodeDataStart(), static_cast<int64>(LibraryBuffer.GetSize()) - OffsetToShaderCode);
	}

	// Returns the container target file this archive was loaded from.
	FORCEINLINE const FContainerTargetFile* GetTargetFile() const
	{
		return TargetFile;
	}
};

} // namespace UE::IoStore::Private
