// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "IO/IoDispatcherBackend.h"
#include "IO/IoEncryption.h"
#include "IO/IoStatus.h"
#include "Memory/MemoryView.h"
#include "Misc/AES.h"
#include "Misc/EnumClassFlags.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

class FIoChunkId;
class FIoContainerId;
struct FIoContainerHeader;
struct FIoOffsetAndLength;
struct FIoSignatureError;
struct FIoStoreTocCompressedBlockEntry;
class FSHAHash;

namespace UE::IoStore
{

enum class ETocMountOptions
{
	None				= 0,
	WithSoftReferences	= 1 << 0,
	FilesOnly			= 1 << 1,
	Last				= FilesOnly
};
ENUM_CLASS_FLAGS(ETocMountOptions);

struct FIoPhysicalFileLocation
{
	FString	Filename;
	uint64	Offset = 0;
	uint64	Size = 0;
	FName	CompressionMethod;
	bool	bEncrypted = false;
};

class IIoChunkReader
{
public:
	virtual ~IIoChunkReader() = default;

	virtual uint64		GetSize() const = 0;
	virtual FIoStatus	Read(uint64 Offset, FMutableMemoryView Dst, FIoSignatureError* OutSignatureError = nullptr) = 0;
};

using FUniqueIoChunkReader = TUniquePtr<IIoChunkReader>;

class IFileIoDispatcherBackend
	: public IIoDispatcherBackend
{
public:
	virtual ~IFileIoDispatcherBackend() = default;

	virtual TIoStatusOr<FIoContainerHeader> Mount(
												const TCHAR* TocPath, 
												int32 Order, 
												const FGuid& EncryptionKeyGuid, 
												const FAES::FAESKey& EncryptionKey, 
												ETocMountOptions Options = ETocMountOptions::None) = 0;
	virtual bool							Unmount(const TCHAR* TocPath) = 0;
	virtual void							ReopenAllFileHandles() = 0;
	virtual TIoStatusOr<FUniqueIoChunkReader> OpenChunkRead(const FIoChunkId& ChunkId) = 0;
	virtual bool							GetPhysicalChunkLocation(const FIoChunkId& ChunkId, FIoPhysicalFileLocation& OutLocation) = 0;
	virtual bool							IsInitialized() const = 0;
};

TSharedPtr<IFileIoDispatcherBackend> MakeFileIoDispatcherBackend();

struct FIoChunkReaderParams
{
	TConstArrayView<FIoStoreTocCompressedBlockEntry>	CompressionBlocks;
	TConstArrayView<FName>								CompressionMethods;
	TConstArrayView<FIoStoreEncryptionIV>				EncryptionIVs;
	FMemoryView											EncryptionKey;
	EIoEncryptionMethod									EncryptionMethod = EIoEncryptionMethod::None;
	uint64												CompressionBlockSize = 0;
	TConstArrayView<FSHAHash>							BlockSignatures;
	bool												bSigned = false;
	FString												ContainerName;
	TFunction<bool(uint64 TocOffset, FString& OutFilename, uint64& OutFileOffset)> GetPartitionFile;
};

TIoStatusOr<FUniqueIoChunkReader> MakeIoChunkReader(const FIoChunkReaderParams& Params, const FIoOffsetAndLength& OffsetAndLength);

bool GetPhysicalIoChunkLocation(const FIoChunkReaderParams& Params, const FIoOffsetAndLength& OffsetAndLength, FIoPhysicalFileLocation& OutLocation);

} // namespace UE::IoStore

inline const TCHAR* LexToString(UE::IoStore::ETocMountOptions MountOptions)
{
	static const TCHAR* Names[]
	{
		TEXT("None"),
		TEXT("WithSoftReferences"),
		TEXT("FilesOnly"),
		TEXT("WithSoftReferences|FilesOnly")
	};
	static_assert(UE_ARRAY_COUNT(Names) == (2 * SIZE_T(UE::IoStore::ETocMountOptions::Last)));

	// Update this if more options are added
	return Names[int32(MountOptions)];
}
