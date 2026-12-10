// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStorePlatformFile.h"
#include "IPlatformFilePak.h"

#include "Algo/BinarySearch.h"
#include "Async/AsyncFileHandle.h"
#include "Async/MappedFileHandle.h"
#include "Async/ManualResetEvent.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "CoreGlobals.h"
#include "FileIoDispatcherBackend.h"
#include "FilePackageStore.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "IO/IoChunkId.h"
#include "IO/IoContainerHeader.h"
#include "IO/IoDirectoryIndex.h"
#include "IO/IoDispatcher.h"
#include "IO/IoStatus.h"
#include "Experimental/IO/IoStatusError.h"
#include "IO/IoStore.h"
#include "IO/PlatformIoDispatcher.h"
#include "IoDispatcherFileBackend.h"
#include "IoStoreSharedMappedFileRegion.h"
#include "Memory/MemoryView.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMiscDefines.h"
#include "MountPaksExArgs.h"
#include "Misc/DateTime.h"
#include "Misc/EncryptionKeyManager.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Greater.h"

using FDirectoryIndexVisitor		= TFunctionRef<bool(FStringView Path, bool bDirectory, uint32 FileData)>;
using FSharedIoDispatcherBackend	= TSharedPtr<UE::IoStore::IFileIoDispatcherBackend>;
using FSharedIoDispatcherBackendRef	= TSharedRef<UE::IoStore::IFileIoDispatcherBackend>;
using FSharedPackageStoreBackend	= TSharedPtr<FFilePackageStoreBackend>;
using FUniqueContainerHeader		= TUniquePtr<FIoContainerHeader>;
using FUniqueDirectoryIndexReader	= TUniquePtr<FIoDirectoryIndexReader>;

namespace UE::IoStore::Private
{

static int32 GReadBlockSize = (256 << 10);
static FAutoConsoleVariableRef CVar_ReadBlockSize(
	TEXT("iostore.FileReadBlockSize"),
	GReadBlockSize,
	TEXT("Block size used when reading files from I/O store containers through the I/O store platform file")
);

static bool GTrimIoStoreDirectoryIndex = true;
static FAutoConsoleVariableRef CVar_TrimIoStoreDirectoryIndex(
	TEXT("iostore.TrimIoStoreDirectoryIndex"),
	GTrimIoStoreDirectoryIndex,
	TEXT("Trim the in-memory directory index of containers mounted by the I/O store platform file to only external files, matching the files the pak platform file indexes from .pak files. When false package files are kept in the index.")
);

static int64 GetReadBlockSize()
{
	return FMath::Max(int64(GReadBlockSize), int64(1));
}

static FString MakeStandardPath(const TCHAR* Path)
{
	FString StandardPath(Path);
	FPaths::MakeStandardFilename(StandardPath);
	return StandardPath;
}

/** Returns true if the directory contains one or more I/O store container files and, unless bAllowPakFiles is set, no .pak files. */
static bool ContainsIoStoreContainers(IPlatformFile& PlatformFile, const FString& Directory, bool bAllowPakFiles)
{
	bool bFoundContainer = false;
	bool bFoundPak = false;
	PlatformFile.IterateDirectory(*Directory, [&bFoundContainer, &bFoundPak, bAllowPakFiles](const TCHAR* FilenameOrDirectory, bool bIsDirectory)
	{
		if (!bIsDirectory)
		{
			const FStringView Extension = FPathViews::GetExtension(FilenameOrDirectory);
			bFoundContainer |= Extension.Equals(TEXTVIEW("utoc"), ESearchCase::IgnoreCase);
			bFoundPak |= Extension.Equals(TEXTVIEW("pak"), ESearchCase::IgnoreCase);
		}
		return bAllowPakFiles ? !bFoundContainer : !bFoundPak;
	});

	return bFoundContainer && (bAllowPakFiles || !bFoundPak);
}

static bool IsContainerFile(const TCHAR* Filename)
{
	const FStringView Extension = FPathViews::GetExtension(Filename);
	return Extension.Equals(TEXTVIEW("ucas"), ESearchCase::IgnoreCase) || Extension.Equals(TEXTVIEW("utoc"), ESearchCase::IgnoreCase);
}

static FString GetPaksDirectory()
{
	return FPaths::ProjectContentDir() / TEXT("Paks");
}

static bool ShouldUseIoStorePlatformFile(IPlatformFile& PlatformFile, const TCHAR* CmdLine)
{
	const bool bAllowPakFiles = FParse::Param(CmdLine, TEXT("IoStoreFile"));
	return ContainsIoStoreContainers(PlatformFile, GetPaksDirectory(), bAllowPakFiles);
}

/** Returns the directory index handle for the specified path or an invalid handle if the directory doesn't exist. */
static FIoDirectoryIndexHandle FindDirectory(const FIoDirectoryIndexReader& DirectoryIndex, FStringView MountPoint, FStringView Path, bool bCaseSensitive)
{
	const ESearchCase::Type SearchCase = bCaseSensitive ? ESearchCase::CaseSensitive : ESearchCase::IgnoreCase;

	FStringView MountPointNoSlash = MountPoint;
	MountPointNoSlash.RemoveSuffix(MountPointNoSlash.EndsWith(TEXT('/')) ? 1 : 0);

	FStringView PathNoSlash = Path;
	PathNoSlash.RemoveSuffix(PathNoSlash.EndsWith(TEXT('/')) ? 1 : 0);

	if (PathNoSlash.Equals(MountPointNoSlash, SearchCase))
	{
		return FIoDirectoryIndexHandle::RootDirectory();
	}

	if (!Path.StartsWith(MountPoint, SearchCase))
	{
		return FIoDirectoryIndexHandle::Invalid();
	}

	FStringView Remainder = Path.RightChop(MountPoint.Len());
	FIoDirectoryIndexHandle Directory = FIoDirectoryIndexHandle::RootDirectory();
	while (!Remainder.IsEmpty() && Directory.IsValid())
	{
		FStringView Segment;
		FPathViews::SplitFirstComponent(Remainder, Segment, Remainder);
		if (Segment.IsEmpty())
		{
			continue;
		}

		FIoDirectoryIndexHandle Child = DirectoryIndex.GetChildDirectory(Directory);
		while (Child.IsValid() && !DirectoryIndex.GetDirectoryName(Child).Equals(Segment, SearchCase))
		{
			Child = DirectoryIndex.GetNextDirectory(Child);
		}
		Directory = Child;
	}

	return Directory;
}

/** Visits all files and then all sub directories of the specified directory. Paths are built by appending entry names to the specified path. */
static bool IterateDirectory(const FIoDirectoryIndexReader& DirectoryIndex, FIoDirectoryIndexHandle Directory, FStringView Path, bool bRecurse, FDirectoryIndexVisitor Visitor)
{
	TStringBuilder<256> PathBuilder;

	for (FIoDirectoryIndexHandle File = DirectoryIndex.GetFile(Directory); File.IsValid(); File = DirectoryIndex.GetNextFile(File))
	{
		PathBuilder.Reset();
		FPathViews::Append(PathBuilder, Path, DirectoryIndex.GetFileName(File));
		if (!Visitor(PathBuilder.ToView(), false, DirectoryIndex.GetFileData(File)))
		{
			return false;
		}
	}

	for (FIoDirectoryIndexHandle Child = DirectoryIndex.GetChildDirectory(Directory); Child.IsValid(); Child = DirectoryIndex.GetNextDirectory(Child))
	{
		PathBuilder.Reset();
		FPathViews::Append(PathBuilder, Path, DirectoryIndex.GetDirectoryName(Child));
		if (!Visitor(PathBuilder.ToView(), true, ~uint32(0)))
		{
			return false;
		}

		if (bRecurse && !IterateDirectory(DirectoryIndex, Child, PathBuilder.ToView(), bRecurse, Visitor))
		{
			return false;
		}
	}

	return true;
}

// Temporary solution until a trimmed directory index is serialized into the TOC.
static FIoStatus TrimIoStoreDirectoryIndex(const FIoDirectoryIndexReader& FullDirectoryIndex, TConstArrayView<FIoChunkId> ChunkIds, FIoDirectoryIndexReader& OutDirectoryIndex)
{
	const FString& MountPoint = FullDirectoryIndex.GetMountPoint();

	FIoDirectoryIndexWriter Writer;
	Writer.SetMountPoint(MountPoint);

	TStringBuilder<512> FullPath;
	IterateDirectory(FullDirectoryIndex, FIoDirectoryIndexHandle::RootDirectory(), FStringView(), true,
		[&Writer, &FullPath, &MountPoint, ChunkIds](FStringView RelativePath, bool bDirectory, uint32 TocEntryIndex)
		{
			if (!bDirectory && ChunkIds.IsValidIndex(int32(TocEntryIndex)) && ChunkIds[int32(TocEntryIndex)].GetChunkType() == EIoChunkType::ExternalFile)
			{
				FullPath.Reset();
				FullPath << MountPoint << RelativePath;
				Writer.SetFileUserData(Writer.AddFile(FullPath.ToView()), TocEntryIndex);
			}
			return true;
		});

	TArray<uint8> Buffer;
	Writer.Flush(Buffer, FAES::FAESKey());
	return OutDirectoryIndex.Initialize(Buffer, FAES::FAESKey());
}

static void BroadcastSignatureError(const FIoSignatureError& Error)
{
	FPakChunkSignatureCheckFailedData FailedData(Error.ContainerName, TPakChunkHash(), TPakChunkHash(), Error.BlockIndex);
#if PAKHASH_USE_CRC
	FailedData.ExpectedHash = GetTypeHash(Error.ExpectedHash);
	FailedData.ReceivedHash = GetTypeHash(Error.ActualHash);
#else
	FailedData.ExpectedHash = Error.ExpectedHash;
	FailedData.ReceivedHash = Error.ActualHash;
#endif
	FPakPlatformFile::BroadcastPakChunkSignatureCheckFailure(FailedData);
}

/** Reads synchronously from the container file and broadcasts signature errors through the I/O dispatcher */
static FIoStatus ReadChunk(UE::IoStore::IIoChunkReader& Reader, uint64 Offset, FMutableMemoryView Dst)
{
	FIoSignatureError BlockSignatureError;
	FIoStatus Status = Reader.Read(Offset, Dst, &BlockSignatureError);
	if (Status.GetErrorCode() == EIoErrorCode::SignatureError)
	{
		FIoDispatcher::Get().OnSignatureError().Broadcast(BlockSignatureError);
	}

	return Status;
}

////////////////////////////////////////////////////////////////////////////////
class FIoStoreFileHandle final
	: public IFileHandle
{
public:
	FIoStoreFileHandle(UE::IoStore::FUniqueIoChunkReader&& InReader, const FIoChunkId& InChunkId);
	virtual ~FIoStoreFileHandle() = default;

	virtual int64	Tell() override;
	virtual bool	Seek(int64 NewPosition) override;
	virtual bool	SeekFromEnd(int64 NewPositionRelativeToEnd = 0) override;
	virtual bool	Read(uint8* Destination, int64 BytesToRead) override;
	virtual bool	ReadAt(uint8* Destination, int64 BytesToRead, int64 Offset) override;
	virtual bool	Write(const uint8* Source, int64 BytesToWrite) override;
	virtual bool	WriteAt(const uint8* Source, int64 BytesToWrite, int64 Offset) override;
	virtual bool	Flush(const bool bFullFlush = false) override;
	virtual bool	Truncate(int64 NewSize) override;
	virtual int64	Size() override;

private:
	bool			ReadBlock(int64 Offset, int64 Length);

	UE::IoStore::FUniqueIoChunkReader				Reader;
	FIoBuffer										Buffer;
	const FIoChunkId								ChunkId;
	const int64										FileSize;
	int64											Pos = 0;
	int64											BlockOffset = 0;
	int64											BufferedSize = 0;
};

////////////////////////////////////////////////////////////////////////////////
FIoStoreFileHandle::FIoStoreFileHandle(UE::IoStore::FUniqueIoChunkReader&& InReader, const FIoChunkId& InChunkId)
	: Reader(MoveTemp(InReader))
	, ChunkId(InChunkId)
	, FileSize(int64(Reader->GetSize()))
{
}

int64 FIoStoreFileHandle::Tell()
{
	return Pos;
}

bool FIoStoreFileHandle::Seek(int64 NewPosition)
{
	if (NewPosition < 0 || NewPosition > FileSize)
	{
		return false;
	}

	Pos = NewPosition;
	return true;
}

bool FIoStoreFileHandle::SeekFromEnd(int64 NewPositionRelativeToEnd)
{
	return Seek(FileSize + NewPositionRelativeToEnd);
}

bool FIoStoreFileHandle::Read(uint8* Destination, int64 BytesToRead)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FIoStoreFileHandle::Read);

	if (BytesToRead < 0 || BytesToRead > FileSize - Pos)
	{
		return false;
	}

	if (BytesToRead >= GetReadBlockSize())
	{
		if (!ReadAt(Destination, BytesToRead, Pos))
		{
			return false;
		}
	}
	else if (BytesToRead > 0)
	{
		if (!ReadBlock(Pos, BytesToRead))
		{
			return false;
		}

		check(BlockOffset <= Pos);
		check(Pos + BytesToRead <= BlockOffset + BufferedSize);

		FMutableMemoryView(Destination, BytesToRead).CopyFrom(Buffer.GetView().Mid(Pos - BlockOffset, BytesToRead));
	}

	Pos += BytesToRead;
	return true;
}

bool FIoStoreFileHandle::ReadAt(uint8* Destination, int64 BytesToRead, int64 Offset)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FIoStoreFileHandle::ReadAt);

	if (BytesToRead == 0)
	{
		return true;
	}

	if (BytesToRead < 0 || Offset < 0 || Offset + BytesToRead > FileSize)
	{
		return false;
	}

	if (FIoStatus Status = ReadChunk(*Reader, uint64(Offset), FMutableMemoryView(Destination, BytesToRead)); !Status.IsOk())
	{
		UE_LOGF(LogPakFile, Warning, "Failed to read chunk '%ls', reason '%ls'", *LexToString(ChunkId), *Status.ToString());
		return false;
	}

	return true;
}

bool FIoStoreFileHandle::Write(const uint8* Source, int64 BytesToWrite)
{
	return false;
}

bool FIoStoreFileHandle::WriteAt(const uint8* Source, int64 BytesToWrite, int64 Offset)
{
	return false;
}

bool FIoStoreFileHandle::Flush(const bool bFullFlush)
{
	return false;
}

bool FIoStoreFileHandle::Truncate(int64 NewSize)
{
	return false;
}

int64 FIoStoreFileHandle::Size()
{
	return FileSize;
}

bool FIoStoreFileHandle::ReadBlock(int64 Offset, int64 Length)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/PakFile"));

	const bool bIsBuffered = BufferedSize > 0 && Offset >= BlockOffset && Offset + Length <= BlockOffset + BufferedSize;
	if (bIsBuffered)
	{
		return true;
	}

	const int64 BlockSize	= GetReadBlockSize();
	const int64 FirstBlock	= Offset / BlockSize;
	const int64 EndBlock	= FMath::DivideAndRoundUp(Offset + Length, BlockSize);

	BlockOffset				= FirstBlock * BlockSize;
	BufferedSize			= 0;
	const int64 ReadSize	= FMath::Min(FileSize - BlockOffset, (EndBlock * BlockSize) - BlockOffset);

	if (int64(Buffer.GetSize()) < ReadSize)
	{
		Buffer = FIoBuffer(ReadSize);
	}

	if (FIoStatus Status = ReadChunk(*Reader, uint64(BlockOffset), Buffer.GetMutableView().Left(ReadSize)); !Status.IsOk())
	{
		UE_LOGF(LogPakFile, Warning, "Failed to read chunk '%ls', reason '%ls'", *LexToString(ChunkId), *Status.ToString());
		return false;
	}

	BufferedSize = ReadSize;
	return true;
}

////////////////////////////////////////////////////////////////////////////////
class FIoStoreAsyncSizeRequest final
	: public IAsyncReadRequest
{
public:
	FIoStoreAsyncSizeRequest(int64 FileSize, FAsyncFileCallBack* Callback);
	virtual ~FIoStoreAsyncSizeRequest() = default;

private:
	virtual void	WaitCompletionImpl(float TimeLimitSeconds) override;
	virtual void	CancelImpl() override { }
	virtual void	ReleaseMemoryOwnershipImpl() override { }
};

////////////////////////////////////////////////////////////////////////////////
FIoStoreAsyncSizeRequest::FIoStoreAsyncSizeRequest(int64 FileSize, FAsyncFileCallBack* Callback)
	: IAsyncReadRequest(Callback, true, nullptr)
{
	Size = FileSize;
	SetComplete();
}

void FIoStoreAsyncSizeRequest::WaitCompletionImpl(float TimeLimitSeconds)
{
	// Even though SetComplete is called in the constructor, the callback can start async tasks that overtake the constructor
	while (!bCompleteAndCallbackCalled.load(std::memory_order_acquire));
}

////////////////////////////////////////////////////////////////////////////////
class FIoStoreAsyncReadRequest final
	: public IAsyncReadRequest
{
public:
	FIoStoreAsyncReadRequest(FAsyncFileCallBack* Callback, int64 InBytesToRead, uint8* UserSuppliedMemory);
	virtual ~FIoStoreAsyncReadRequest();

	void			Issue(const FIoChunkId& ChunkId, int64 Offset, int32 Priority);
	void			ReadSync(UE::IoStore::IIoChunkReader* Reader, const FIoChunkId& ChunkId, int64 Offset);

private:
	virtual void	WaitCompletionImpl(float TimeLimitSeconds) override;
	virtual void	CancelImpl() override;
	virtual void	ReleaseMemoryOwnershipImpl() override;

	FIoRequest Request;
	UE::FManualResetEvent DoneEvent;
	const int64 BytesToRead;
};

////////////////////////////////////////////////////////////////////////////////
FIoStoreAsyncReadRequest::FIoStoreAsyncReadRequest(FAsyncFileCallBack* Callback, int64 InBytesToRead, uint8* UserSuppliedMemory)
	: IAsyncReadRequest(Callback, false, UserSuppliedMemory)
	, BytesToRead(InBytesToRead)
{
	if (!bUserSuppliedMemory)
	{
		Memory = (uint8*)FMemory::Malloc(BytesToRead);
	}
}

FIoStoreAsyncReadRequest::~FIoStoreAsyncReadRequest()
{
	DoneEvent.Wait();

	if (Memory && !bUserSuppliedMemory)
	{
		FMemory::Free(Memory);
	}
	Memory = nullptr;
}

void FIoStoreAsyncReadRequest::Issue(const FIoChunkId& ChunkId, int64 Offset, int32 Priority)
{
	FIoBatch Batch = FIoDispatcher::Get().NewBatch();
	Request = Batch.ReadWithCallback(ChunkId, FIoReadOptions(Offset, BytesToRead, Memory), Priority,
		[this](TIoStatusOr<FIoBuffer> Result)
		{
			if (!Result.Status().IsOk())
			{
				bCanceled = true;
			}
			SetDataComplete();
			SetAllComplete();
			DoneEvent.Notify();
		});

	Batch.Issue();
}

void FIoStoreAsyncReadRequest::ReadSync(UE::IoStore::IIoChunkReader* Reader, const FIoChunkId& ChunkId, int64 Offset)
{
	if (Reader == nullptr)
	{
		bCanceled = true;
	}
	else if (FIoStatus Status = ReadChunk(*Reader, uint64(Offset), FMutableMemoryView(Memory, uint64(BytesToRead))); !Status.IsOk())
	{
		UE_LOGF(LogPakFile, Warning, "Failed to read chunk '%ls', reason '%ls'", *LexToString(ChunkId), *Status.ToString());
		bCanceled = true;
	}

	SetDataComplete();
	SetAllComplete();
	DoneEvent.Notify();
}

void FIoStoreAsyncReadRequest::WaitCompletionImpl(float TimeLimitSeconds)
{
	DoneEvent.WaitFor(TimeLimitSeconds <= 0.0f ? FMonotonicTimeSpan::Infinity() : FMonotonicTimeSpan::FromSeconds(TimeLimitSeconds));
}

void FIoStoreAsyncReadRequest::CancelImpl()
{
	if (!Request.Status().IsCompleted())
	{
		Request.Cancel();
	}
}

void FIoStoreAsyncReadRequest::ReleaseMemoryOwnershipImpl()
{
}

////////////////////////////////////////////////////////////////////////////////
class FIoStoreAsyncReadFileHandle final
	: public IAsyncReadFileHandle
{
public:
	FIoStoreAsyncReadFileHandle(FSharedIoDispatcherBackendRef InBackend, const FIoChunkId& InChunkId, int64 InFileSize);
	virtual ~FIoStoreAsyncReadFileHandle() = default;

	virtual IAsyncReadRequest*	SizeRequest(FAsyncFileCallBack* CompleteCallback = nullptr) override;
	virtual IAsyncReadRequest*	ReadRequest(
									int64 Offset,
									int64 BytesToRead,
									EAsyncIOPriorityAndFlags PriorityAndFlags = AIOP_Normal,
									FAsyncFileCallBack* CompleteCallback = nullptr,
									uint8* UserSuppliedMemory = nullptr) override;

private:
	UE::IoStore::IIoChunkReader* GetOrOpenReader();

	FSharedIoDispatcherBackendRef Backend;
	const FIoChunkId ChunkId;
	const int64 FileSize;
	UE::IoStore::FUniqueIoChunkReader Reader;
	UE::FMutex ReaderMutex;
};

////////////////////////////////////////////////////////////////////////////////
FIoStoreAsyncReadFileHandle::FIoStoreAsyncReadFileHandle(FSharedIoDispatcherBackendRef InBackend, const FIoChunkId& InChunkId, int64 InFileSize)
	: Backend(MoveTemp(InBackend))
	, ChunkId(InChunkId)
	, FileSize(InFileSize)
{
}

IAsyncReadRequest* FIoStoreAsyncReadFileHandle::SizeRequest(FAsyncFileCallBack* CompleteCallback)
{
	return new FIoStoreAsyncSizeRequest(FileSize, CompleteCallback);
}

IAsyncReadRequest* FIoStoreAsyncReadFileHandle::ReadRequest(
	int64 Offset,
	int64 BytesToRead,
	EAsyncIOPriorityAndFlags PriorityAndFlags,
	FAsyncFileCallBack* CompleteCallback,
	uint8* UserSuppliedMemory)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/PakFile"));

	if (BytesToRead == MAX_int64)
	{
		BytesToRead = FileSize - Offset;
	}

	FIoStoreAsyncReadRequest* Request = new FIoStoreAsyncReadRequest(CompleteCallback, BytesToRead, UserSuppliedMemory);
	if (Backend->IsInitialized())
	{
		Request->Issue(ChunkId, Offset, ConvertToIoDispatcherPriority(PriorityAndFlags));
	}
	else
	{
		// The I/O dispatcher threads are not running yet during early startup
		Request->ReadSync(GetOrOpenReader(), ChunkId, Offset);
	}
	return Request;
}

UE::IoStore::IIoChunkReader* FIoStoreAsyncReadFileHandle::GetOrOpenReader()
{
	UE::TUniqueLock Lock(ReaderMutex);
	if (!Reader.IsValid())
	{
		TIoStatusOr<UE::IoStore::FUniqueIoChunkReader> Status = Backend->OpenChunkRead(ChunkId);
		if (!Status.IsOk())
		{
			UE_LOGF(LogPakFile, Warning, "Failed to open chunk '%ls', reason '%ls'", *LexToString(ChunkId), *Status.Status().ToString());
			return nullptr;
		}
		Reader = Status.ConsumeValueOrDie();
	}

	return Reader.Get();
}

////////////////////////////////////////////////////////////////////////////////
/**
 * Maps a chunk stored uncompressed and unencrypted in a container as if it were a file of its own.
 * Each region is mapped by the I/O dispatcher backend, see IIoDispatcherBackend::OpenMapped.
 */
class FIoStoreMappedFileHandle final
	: public IMappedFileHandle
{
public:
									FIoStoreMappedFileHandle(FSharedIoDispatcherBackendRef InBackend, const FIoChunkId& InChunkId, int64 InFileSize);

	virtual IMappedFileRegion*		MapRegion(int64 Offset = 0, int64 BytesToMap = MAX_int64, FFileMappingFlags Flags = EMappedFileFlags::ENone) override;

private:
	FSharedIoDispatcherBackendRef	Backend;
	FIoChunkId						ChunkId;
};

////////////////////////////////////////////////////////////////////////////////
FIoStoreMappedFileHandle::FIoStoreMappedFileHandle(FSharedIoDispatcherBackendRef InBackend, const FIoChunkId& InChunkId, int64 InFileSize)
	: IMappedFileHandle(InFileSize)
	, Backend(MoveTemp(InBackend))
	, ChunkId(InChunkId)
{
}

IMappedFileRegion* FIoStoreMappedFileHandle::MapRegion(int64 Offset /*= 0*/, int64 BytesToMap /*= MAX_int64*/, FFileMappingFlags Flags /*= EMappedFileFlags::ENone*/)
{
	// Container data is read-only
	if (EnumHasAnyFlags(Flags.Flags, EMappedFileFlags::EFileWritable))
	{
		return nullptr;
	}

	const int64 FileSize = GetFileSize();
	if (Offset < 0 || Offset >= FileSize || BytesToMap <= 0)
	{
		return nullptr;
	}

	BytesToMap = FMath::Min<int64>(BytesToMap, FileSize - Offset);
	TIoStatusOr<FIoMappedRegion> Status = Backend->OpenMapped(ChunkId, FIoReadOptions(Offset, BytesToMap));
	if (!Status.IsOk())
	{
		return nullptr;
	}

	FIoMappedRegion Mapped = Status.ConsumeValueOrDie();
	TSharedPtr<IMappedFileHandle> MappedHandle(Mapped.MappedFileHandle);
	TUniquePtr<IMappedFileRegion> MappedRegion(Mapped.MappedFileRegion);
	if (EnumHasAnyFlags(Flags.Flags, EMappedFileFlags::EPreloadHint))
	{
		MappedRegion->PreloadHint();
	}

	return new FSharedMappedFileRegion(MoveTemp(MappedHandle), MoveTemp(MappedRegion));
}

////////////////////////////////////////////////////////////////////////////////
class FSkipVisitedDirectoryVisitor final
	: public IPlatformFile::FDirectoryVisitor
{
public:
	FSkipVisitedDirectoryVisitor(IPlatformFile::FDirectoryVisitor& InInner, const TSet<FString>& InVisited);

	virtual bool	Visit(const TCHAR* FilenameOrDirectory, bool bIsDirectory) override;

private:
	IPlatformFile::FDirectoryVisitor& Inner;
	const TSet<FString>& Visited;
};

////////////////////////////////////////////////////////////////////////////////
FSkipVisitedDirectoryVisitor::FSkipVisitedDirectoryVisitor(IPlatformFile::FDirectoryVisitor& InInner, const TSet<FString>& InVisited)
	: IPlatformFile::FDirectoryVisitor(InInner.DirectoryVisitorFlags)
	, Inner(InInner)
	, Visited(InVisited)
{
}

bool FSkipVisitedDirectoryVisitor::Visit(const TCHAR* FilenameOrDirectory, bool bIsDirectory)
{
	if (Visited.Contains(MakeStandardPath(FilenameOrDirectory)))
	{
		return true;
	}

	return Inner.CallShouldVisitAndVisit(FilenameOrDirectory, bIsDirectory);
}

////////////////////////////////////////////////////////////////////////////////
class FSkipVisitedDirectoryStatVisitor final
	: public IPlatformFile::FDirectoryStatVisitor
{
public:
	FSkipVisitedDirectoryStatVisitor(IPlatformFile::FDirectoryStatVisitor& InInner, const TSet<FString>& InVisited);

	virtual bool	Visit(const TCHAR* FilenameOrDirectory, const FFileStatData& StatData) override;

private:
	IPlatformFile::FDirectoryStatVisitor& Inner;
	const TSet<FString>& Visited;
};

////////////////////////////////////////////////////////////////////////////////
FSkipVisitedDirectoryStatVisitor::FSkipVisitedDirectoryStatVisitor(IPlatformFile::FDirectoryStatVisitor& InInner, const TSet<FString>& InVisited)
	: Inner(InInner)
	, Visited(InVisited)
{
}

bool FSkipVisitedDirectoryStatVisitor::Visit(const TCHAR* FilenameOrDirectory, const FFileStatData& StatData)
{
	if (Visited.Contains(MakeStandardPath(FilenameOrDirectory)))
	{
		return true;
	}

	return Inner.CallShouldVisitAndVisit(FilenameOrDirectory, StatData);
}

} // namespace UE::IoStore::Private

////////////////////////////////////////////////////////////////////////////////
class FIoStorePlatformFile final
	: public FPakPlatformFile
{
	class FMountedContainer final
		: public FRefCountedObject
		, public FPakFileBase
	{
	public:
		FMountedContainer(
			FString&& InPath,
			TUniquePtr<FIoContainerHeader>&& InContainerHeader,
			TUniquePtr<FIoDirectoryIndexReader>&& InDirectoryIndex,
			int32 InChunkIndex,
			int32 InOrder);

		virtual void					AddRef() const override;
		virtual FReturnedRefCountValue	Release() const override;
		virtual FReturnedRefCountValue	GetRefCount() const override;

		virtual const FString&	PakGetPakFilename() const override;
		virtual const FString&	PakGetMountPoint() const override;
		virtual int32			PakGetPakchunkIndex() const override;
		virtual bool			PakContains(const FString& Filename) const override;
		virtual void			PakVisitPrunedFilenames(IPlatformFile::FDirectoryVisitor& Visitor) const override;
		virtual int32			GetNumFiles() const override;

		FString						Path;
		FUniqueContainerHeader		ContainerHeader;
		FUniqueDirectoryIndexReader	DirectoryIndex;
		int32						ChunkIndex;
		int32						Order;
		int32						NumFiles = 0;
	};

	using FSharedMountedContainer = TRefCountPtr<FMountedContainer>;

	class FMountedContainers
	{
	public:
		IPakFile*				Add(FSharedMountedContainer&& Container);
		void					Remove(const FSharedMountedContainer& Container);
		FSharedMountedContainer	GetByPath(const FString& Path);

		template<typename TAppendable>
		void					Get(TAppendable& Out);

	private:
		TArray<FSharedMountedContainer> Containers;
		UE::FMutex						Mutex;
	};

	struct FDeferredContainer
	{
		TUniquePtr<FIoStoreTocResource> Toc;
		FString							Path;
		int32							Order = INDEX_NONE;
		UE::IoStore::ETocMountOptions	MountOptions = UE::IoStore::ETocMountOptions::None;
	};

	class FDeferredContainers
	{
	public:
		void					Add(FDeferredContainer&& Container);
		bool					GetByEncryptionKey(const FGuid& KeyGuid, TArray<FDeferredContainer>& Out);
		bool					ContainsChunkIndex(int32 ChunkIndex);
		bool					AnyChunks();

	private:
		TArray<FDeferredContainer>	Containers;
		UE::FMutex					Mutex;
	};

public:

	//~ For visibility of overloads we don't override
	using IPlatformFile::IterateDirectory;
	using IPlatformFile::IterateDirectoryRecursively;
	using IPlatformFile::IterateDirectoryStat;
	using IPlatformFile::IterateDirectoryStatRecursively;
	using IPlatformFile::OpenRead;
	using IPlatformFile::OpenWrite;
	using IPlatformFile::OpenAsyncRead;

	FIoStorePlatformFile() = default;
	virtual ~FIoStorePlatformFile();

	//~ Begin FPakPlatformFile Interface
	virtual EChunkLocation::Type	GetPakChunkLocation(int32 InPakchunkIndex) const override;
	virtual bool					AnyChunksAvailable() const override;
	virtual void					GetMountedPakFilenames(TArray<FString>& PakFilenames) override;
	virtual void					GetMountedPakFilenames(TSet<FString>& PakFilenames) override;
	virtual void					GetMountedChunkIds(TSet<int32>& OutChunkIds) override;
	virtual void					OptimizeMemoryUsageForMountedPaks() override;
	virtual bool					Mount(const TCHAR* InPakFilename, uint32 PakOrder, const TCHAR* InPath = nullptr, bool bLoadIndex = true) override;
	virtual bool					Unmount(const TCHAR* InPakFilename) override;
	virtual int32					MountAllPakFiles(const TArray<FString>& PakFolders) override;
	virtual int32					MountAllPakFiles(const TArray<FString>& PakFolders, const FString& WildCard) override;
	virtual bool					ReloadPakReaders() override;
	virtual void					MakeUniquePakFilesForTheseFiles(const TArray<TArray<FString>>& InFiles) override;
	virtual bool					FindFileInPakFiles(const TCHAR* Filename) override;
	virtual bool					FindFileInPakFiles(const TCHAR* Filename, FPakFileRef& OutPakFile) override;
	virtual bool					FindFileInPakFiles(const TCHAR* Filename, FPakPhysicalFileLocation& OutLocation) override;
	virtual bool					FindFileInPakFiles(const TCHAR* Filename, FPakFileRef& OutPakFile, FPakPhysicalFileLocation& OutLocation) override;
	virtual void					RefreshPakChunkIndicies() override;
	virtual void					GetPrunedFilenamesInChunk(const FString& InPakFilename, const TArray<int32>& InChunkIDs, TArray<FString>& OutFileList) override;
	virtual void					GetPrunedFilenamesInPakFile(const FString& InPakFilename, TArray<FString>& OutFileList) override;
	virtual void					ReleaseOldReaders() override;
	virtual void					ForEachMountedPak(TFunctionRef<void(const FPakFileBase& PakFile, uint32 ReadOrder)> Callback) const override;
	virtual void					GetIostoreContainerFilenames(const FString& InContainerName, TArray<FString>& OutFileList) override;
	virtual void					GetIostoreFilenamesByBlockIndex(const FString& InContainerName, const TArray<int32>& InBlockIndex, TArray<FString>& OutFileList) override;
	virtual void					ForeachPackageInIostore(TFunctionRef<bool(FName)> Predicate) override;
	//~ End FPakPlatformFile Interface

	//~ Begin IPlatformFile Interface
	virtual bool					ShouldBeUsed(IPlatformFile* Inner, const TCHAR* CmdLine) const override;
	virtual bool					Initialize(IPlatformFile* Inner, const TCHAR* CmdLine) override;
	virtual IPlatformFile*			GetLowerLevel() override;
	virtual void					SetLowerLevel(IPlatformFile* NewLowerLevel) override;
	virtual const TCHAR*			GetName() const override;
	virtual bool					FileExists(const TCHAR* Filename) override;
	virtual int64					FileSize(const TCHAR* Filename) override;
	virtual bool					DeleteFile(const TCHAR* Filename) override;
	virtual bool					IsReadOnly(const TCHAR* Filename) override;
	virtual bool					MoveFile(const TCHAR* To, const TCHAR* From) override;
	virtual bool					SetReadOnly(const TCHAR* Filename, bool bNewReadOnlyValue) override;
	virtual FDateTime				GetTimeStamp(const TCHAR* Filename) override;
	virtual void					SetTimeStamp(const TCHAR* Filename, FDateTime DateTime) override;
	virtual FDateTime				GetAccessTimeStamp(const TCHAR* Filename) override;
	virtual FString					GetFilenameOnDisk(const TCHAR* Filename) override;
	virtual IFileHandle*			OpenRead(const TCHAR* Filename, bool bAllowWrite = false) override;
	virtual IFileHandle*			OpenWrite(const TCHAR* Filename, bool bAppend = false, bool bAllowRead = false) override;
	virtual IAsyncReadFileHandle*	OpenAsyncRead(const TCHAR* Filename, bool bAllowWrite = false) override;
	virtual FOpenMappedResult		OpenMappedEx(const TCHAR* Filename, EOpenReadFlags OpenOptions = EOpenReadFlags::None, int64 MaximumSize = 0) override;
	virtual FOpenMappedResult		OpenMappedEx2(const TCHAR* Filename, EOpenMappedFlags OpenOptions = EOpenMappedFlags::None, int64 MaximumSize = 0) override;
	virtual bool					DirectoryExists(const TCHAR* Directory) override;
	virtual bool					CreateDirectory(const TCHAR* Directory) override;
	virtual bool					DeleteDirectory(const TCHAR* Directory) override;
	virtual FFileStatData			GetStatData(const TCHAR* FilenameOrDirectory) override;
	virtual bool					IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor) override;
	virtual bool					IterateDirectoryRecursively(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor) override;
	virtual bool					IterateDirectoryStat(const TCHAR* Directory, IPlatformFile::FDirectoryStatVisitor& Visitor) override;
	virtual bool					IterateDirectoryStatRecursively(const TCHAR* Directory, IPlatformFile::FDirectoryStatVisitor& Visitor) override;
	virtual FString					ConvertToAbsolutePathForExternalAppForRead(const TCHAR* Filename) override;
	virtual bool					SendMessageToServer(const TCHAR* Message, IPlatformFile::IFileServerMessageHandler* Handler) override;
	//~ End IPlatformFile Interface

private:
	bool							IterateDirectoryInternal(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor, bool bRecurse, TSet<FString>& OutVisited);
	bool							IterateDirectoryStatInternal(const TCHAR* Directory, IPlatformFile::FDirectoryStatVisitor& Visitor, bool bRecurse, TSet<FString>& OutVisited);
	bool							DirectoryExistsInternal(const TCHAR* Directory);
	bool							IsNonPakFilenameAllowed(const TCHAR* Filename) const;
	int64							GetChunkSize(const FIoChunkId& ChunkId) const;
	int64							GetChunkSize(const TCHAR* Filename, FIoChunkId& OutChunkId) const;
	int64							GetChunkSize(const TCHAR* Filename) const;
	FSharedMountedContainer			FindContainer(const FString& InContainerName);
	FSharedMountedContainer			FindContainerContainingFile(const TCHAR* Filename);
	bool							GetPhysicalFileLocation(const TCHAR* Filename, FPakPhysicalFileLocation& OutLocation);
	FOpenMappedResult				OpenMappedChunk(const TCHAR* Filename, const FIoChunkId& ChunkId, bool bOpenForWrite, int64 MaximumSize);

	IPakFile*						OnMountContainer(const FString& Path, int32 Order);
	bool							OnMountContainersEx(TArrayView<UE::FMountPaksExArgs> MountArgs);
	int32							OnMountAllContainers(const TArray<FString>& Directories);
	bool							OnUnmountContainer(const FString& Path);
	void							OnEncryptionKeyAdded(const FGuid& KeyGuid, const FAES::FAESKey& Key);

	TIoStatusOr<IPakFile*>			MountContainer(const FString& Path, int32 Order, UE::IoStore::ETocMountOptions MountOptions);
	TIoStatusOr<IPakFile*>			MountContainer(TUniquePtr<FIoStoreTocResource>&& Toc, const FAES::FAESKey& EncryptionKey, const FString& Path, int32 Order, UE::IoStore::ETocMountOptions MountOptions);
	bool							UnmountContainer(const FString& Path);
	int32							MountAllContainers(const TArray<FString>& Directories, const FString& WildCard);
	int32							MountContainers(const TArray<FString>& ContainerFiles);

	FDateTime						GlobalTimestamp;
	mutable FMountedContainers		MountedContainers;
	mutable FDeferredContainers		DeferredContainers;
	IPlatformFile*					LowerLevel = nullptr;
	const TCHAR*					PreviousPakExt = nullptr;
	FSharedIoDispatcherBackend		IoDispatcherBackend;
	FSharedPackageStoreBackend		PackageStoreBackend;
	FDelegateHandle					OnKeyAddedHandle;
	FDelegateHandle					SignatureErrorHandle;
	std::atomic<bool>				bHasMountedContainer{ false };
	bool							bInitialized = false;
};

////////////////////////////////////////////////////////////////////////////////
FIoStorePlatformFile::FMountedContainer::FMountedContainer(
	FString&& InPath,
	TUniquePtr<FIoContainerHeader>&& InContainerHeader,
	TUniquePtr<FIoDirectoryIndexReader>&& InDirectoryIndex,
	int32 InChunkIndex,
	int32 InOrder)
		: Path(MoveTemp(InPath))
		, ContainerHeader(MoveTemp(InContainerHeader))
		, DirectoryIndex(MoveTemp(InDirectoryIndex))
		, ChunkIndex(InChunkIndex)
		, Order(InOrder)
{
	UE::IoStore::Private::IterateDirectory(*DirectoryIndex, FIoDirectoryIndexHandle::RootDirectory(), FStringView(), true,
		[this](FStringView, bool bDirectory, uint32)
		{
			NumFiles += bDirectory ? 0 : 1;
			return true;
		});
}

void FIoStorePlatformFile::FMountedContainer::AddRef() const
{
	FRefCountedObject::AddRef();
}

FReturnedRefCountValue FIoStorePlatformFile::FMountedContainer::Release() const
{
	return FRefCountedObject::Release();
}

FReturnedRefCountValue FIoStorePlatformFile::FMountedContainer::GetRefCount() const
{
	return FRefCountedObject::GetRefCount();
}

const FString& FIoStorePlatformFile::FMountedContainer::PakGetPakFilename() const
{
	return Path;
}

const FString& FIoStorePlatformFile::FMountedContainer::PakGetMountPoint() const
{
	return DirectoryIndex->GetMountPoint();
}

int32 FIoStorePlatformFile::FMountedContainer::PakGetPakchunkIndex() const
{
	return ChunkIndex;
}

bool FIoStorePlatformFile::FMountedContainer::PakContains(const FString& Filename) const
{
	const FString StandardFilename = UE::IoStore::Private::MakeStandardPath(*Filename);
	const FStringView DirectoryName = FPathViews::GetPath(StandardFilename);
	const FStringView CleanFilename = FPathViews::GetCleanFilename(StandardFilename);
	const bool bCaseSensitive = false;

	const FIoDirectoryIndexHandle Directory = UE::IoStore::Private::FindDirectory(*DirectoryIndex, DirectoryIndex->GetMountPoint(), DirectoryName, bCaseSensitive);
	if (!Directory.IsValid())
	{
		return false;
	}

	for (FIoDirectoryIndexHandle File = DirectoryIndex->GetFile(Directory); File.IsValid(); File = DirectoryIndex->GetNextFile(File))
	{
		if (DirectoryIndex->GetFileName(File).Equals(CleanFilename, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}

	return false;
}

void FIoStorePlatformFile::FMountedContainer::PakVisitPrunedFilenames(IPlatformFile::FDirectoryVisitor& Visitor) const
{
	UE::IoStore::Private::IterateDirectory(*DirectoryIndex, FIoDirectoryIndexHandle::RootDirectory(), FStringView(), true,
		[&Visitor](FStringView RelativePath, bool bDirectory, uint32)
		{
			return bDirectory || Visitor.CallShouldVisitAndVisit(*FString(RelativePath), false);
		});
}

int32 FIoStorePlatformFile::FMountedContainer::GetNumFiles() const
{
	return NumFiles;
}

////////////////////////////////////////////////////////////////////////////////
IPakFile* FIoStorePlatformFile::FMountedContainers::Add(FSharedMountedContainer&& Container)
{
	IPakFile* Pak = Container.GetReference();
	UE::TUniqueLock Lock(Mutex);
	const int32 Index = Algo::UpperBoundBy(Containers, Container->Order, &FMountedContainer::Order, TGreater<>());
	Containers.Insert(MoveTemp(Container), Index);
	return Pak;
}

void FIoStorePlatformFile::FMountedContainers::Remove(const FSharedMountedContainer& Container)
{
	UE::TUniqueLock Lock(Mutex);
	Containers.Remove(Container);
}

FIoStorePlatformFile::FSharedMountedContainer FIoStorePlatformFile::FMountedContainers::GetByPath(const FString& Path)
{
	const FString BasePath = FPaths::ChangeExtension(Path, FString());

	UE::TUniqueLock Lock(Mutex);
	for (const FSharedMountedContainer& Container : Containers)
	{
		if (FPaths::ChangeExtension(Container->Path, FString()) == BasePath)
		{
			return Container;
		}
	}

	return FSharedMountedContainer();
}

template<typename TAppendable>
void FIoStorePlatformFile::FMountedContainers::Get(TAppendable& Out)
{
	UE::TUniqueLock Lock(Mutex);
	Out.Append(Containers);
}

////////////////////////////////////////////////////////////////////////////////
void FIoStorePlatformFile::FDeferredContainers::Add(FDeferredContainer&& Container)
{
	UE::TUniqueLock Lock(Mutex);
	Containers.Add(MoveTemp(Container));
}

bool FIoStorePlatformFile::FDeferredContainers::GetByEncryptionKey(const FGuid& KeyGuid, TArray<FDeferredContainer>& Out)
{
	UE::TUniqueLock Lock(Mutex);
	for (int32 Idx = Containers.Num() - 1; Idx >= 0; --Idx)
	{
		if (Containers[Idx].Toc->Header.EncryptionKeyGuid == KeyGuid)
		{
			Out.Add(MoveTemp(Containers[Idx]));
			Containers.RemoveAtSwap(Idx);
		}
	}

	return !Out.IsEmpty();
}

bool FIoStorePlatformFile::FDeferredContainers::ContainsChunkIndex(int32 ChunkIndex)
{
	UE::TUniqueLock Lock(Mutex);
	for (const FDeferredContainer& Container : Containers)
	{
		if (FPlatformMisc::GetPakchunkIndexFromPakFile(Container.Path) == ChunkIndex)
		{
			return true;
		}
	}

	return false;
}

bool FIoStorePlatformFile::FDeferredContainers::AnyChunks()
{
	UE::TUniqueLock Lock(Mutex);
	for (const FDeferredContainer& Container : Containers)
	{
		if (FPlatformMisc::GetPakchunkIndexFromPakFile(Container.Path) != INDEX_NONE)
		{
			return true;
		}
	}

	return false;
}

////////////////////////////////////////////////////////////////////////////////
FIoStorePlatformFile::~FIoStorePlatformFile()
{
	if (bInitialized)
	{
		FPakFileExt::Pak = PreviousPakExt;
		FCoreDelegates::MountPak.Unbind();
		FCoreDelegates::OnMountAllPakFiles.Unbind();
		FCoreDelegates::OnUnmountPak.Unbind();
		FCoreDelegates::OnOptimizeMemoryUsageForMountedPaks.Unbind();
		FCoreDelegates::MountPaksEx.Unbind();
		UE::FEncryptionKeyManager::Get().OnKeyAdded().Remove(OnKeyAddedHandle);
		if (FIoDispatcher::IsInitialized())
		{
			FIoDispatcher::Get().OnSignatureError().Remove(SignatureErrorHandle);
		}
	}
}

EChunkLocation::Type FIoStorePlatformFile::GetPakChunkLocation(int32 InPakchunkIndex) const
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	for (const FSharedMountedContainer& Container : Containers)
	{
		if (Container->ChunkIndex == InPakchunkIndex)
		{
			return EChunkLocation::LocalFast;
		}
	}

	return DeferredContainers.ContainsChunkIndex(InPakchunkIndex) ? EChunkLocation::NotAvailable : EChunkLocation::DoesNotExist;
}

bool FIoStorePlatformFile::AnyChunksAvailable() const
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	for (const FSharedMountedContainer& Container : Containers)
	{
		if (Container->ChunkIndex != INDEX_NONE)
		{
			return true;
		}
	}

	return DeferredContainers.AnyChunks();
}

void FIoStorePlatformFile::GetMountedPakFilenames(TArray<FString>& PakFilenames)
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	PakFilenames.Empty(Containers.Num());
	for (const FSharedMountedContainer& Container : Containers)
	{
		PakFilenames.Add(Container->Path);
	}
}

void FIoStorePlatformFile::GetMountedPakFilenames(TSet<FString>& PakFilenames)
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	PakFilenames.Empty(Containers.Num());
	for (const FSharedMountedContainer& Container : Containers)
	{
		PakFilenames.Add(Container->Path);
	}
}

void FIoStorePlatformFile::GetMountedChunkIds(TSet<int32>& OutChunkIds)
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	OutChunkIds.Empty(Containers.Num());
	for (const FSharedMountedContainer& Container : Containers)
	{
		OutChunkIds.Add(Container->ChunkIndex);
	}
}

void FIoStorePlatformFile::OptimizeMemoryUsageForMountedPaks()
{
	UE_LOGF(LogPakFile, Log, "Optimizing memory for mounted container(s)");
}

bool FIoStorePlatformFile::Mount(const TCHAR* InPakFilename, uint32 PakOrder, const TCHAR* InPath /*= nullptr*/, bool bLoadIndex /*= true*/)
{
	UE_CLOGF(InPath != nullptr, LogPakFile, Warning, "Mount point override '%ls' for container '%ls' is not supported, using the container mount point", InPath, InPakFilename);
	return MountContainer(InPakFilename, int32(PakOrder), UE::IoStore::ETocMountOptions::None).IsOk();
}

bool FIoStorePlatformFile::Unmount(const TCHAR* InPakFilename)
{
	return UnmountContainer(InPakFilename);
}

int32 FIoStorePlatformFile::MountAllPakFiles(const TArray<FString>& PakFolders)
{
	return MountAllContainers(PakFolders, TEXT("*"));
}

int32 FIoStorePlatformFile::MountAllPakFiles(const TArray<FString>& PakFolders, const FString& WildCard)
{
	return MountAllContainers(PakFolders, WildCard);
}

bool FIoStorePlatformFile::ReloadPakReaders()
{
	if (IoDispatcherBackend.IsValid())
	{
		IoDispatcherBackend->ReopenAllFileHandles();
	}

	return true;
}

void FIoStorePlatformFile::MakeUniquePakFilesForTheseFiles(const TArray<TArray<FString>>& InFiles)
{
	UE_LOGF(LogPakFile, Warning, "MakeUniquePakFilesForTheseFiles is not supported by the I/O store platform file");
}

bool FIoStorePlatformFile::FindFileInPakFiles(const TCHAR* Filename)
{
	return GetChunkSize(Filename) >= 0;
}

bool FIoStorePlatformFile::FindFileInPakFiles(const TCHAR* Filename, FPakFileRef& OutPakFile)
{
	if (GetChunkSize(Filename) < 0)
	{
		return false;
	}

	OutPakFile = FPakFileRef(FindContainerContainingFile(Filename).GetReference());
	return OutPakFile.IsValid();
}

bool FIoStorePlatformFile::FindFileInPakFiles(const TCHAR* Filename, FPakPhysicalFileLocation& OutLocation)
{
	return GetPhysicalFileLocation(Filename, OutLocation);
}

bool FIoStorePlatformFile::FindFileInPakFiles(const TCHAR* Filename, FPakFileRef& OutPakFile, FPakPhysicalFileLocation& OutLocation)
{
	if (!GetPhysicalFileLocation(Filename, OutLocation))
	{
		return false;
	}

	OutPakFile = FPakFileRef(FindContainerContainingFile(Filename).GetReference());
	return OutPakFile.IsValid();
}

bool FIoStorePlatformFile::GetPhysicalFileLocation(const TCHAR* Filename, FPakPhysicalFileLocation& OutLocation)
{
	FIoChunkId ChunkId;
	if (GetChunkSize(Filename, ChunkId) < 0)
	{
		return false;
	}

	UE::IoStore::FIoPhysicalFileLocation ChunkLocation;
	if (!IoDispatcherBackend->GetPhysicalChunkLocation(ChunkId, ChunkLocation))
	{
		return false;
	}

	OutLocation = FPakPhysicalFileLocation
	{
		.Filename = MoveTemp(ChunkLocation.Filename),
		.Offset = int64(ChunkLocation.Offset),
		.Size = int64(ChunkLocation.Size),
		.CompressionMethod = ChunkLocation.CompressionMethod,
		.bEncrypted = ChunkLocation.bEncrypted
	};
	return true;
}

void FIoStorePlatformFile::RefreshPakChunkIndicies()
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	for (const FSharedMountedContainer& Container : Containers)
	{
		if (Container->ChunkIndex == INDEX_NONE)
		{
			Container->ChunkIndex = FPlatformMisc::GetPakchunkIndexFromPakFile(Container->Path);
		}
	}
}

void FIoStorePlatformFile::GetPrunedFilenamesInChunk(const FString& InPakFilename, const TArray<int32>& InChunkIDs, TArray<FString>& OutFileList)
{
	// Signature chunks are a .pak concept, I/O store containers verify blocks through the I/O dispatcher
}

void FIoStorePlatformFile::GetPrunedFilenamesInPakFile(const FString& InPakFilename, TArray<FString>& OutFileList)
{
	if (FSharedMountedContainer Container = MountedContainers.GetByPath(InPakFilename))
	{
		const FIoDirectoryIndexReader& DirectoryIndex = *Container->DirectoryIndex;
		UE::IoStore::Private::IterateDirectory(DirectoryIndex, FIoDirectoryIndexHandle::RootDirectory(), DirectoryIndex.GetMountPoint(), true,
			[&OutFileList](FStringView FullPath, bool bDirectory, uint32)
			{
				if (!bDirectory)
				{
					OutFileList.Emplace(FullPath);
				}
				return true;
			});
	}
}

void FIoStorePlatformFile::ReleaseOldReaders()
{
}

void FIoStorePlatformFile::ForEachMountedPak(TFunctionRef<void(const FPakFileBase& PakFile, uint32 ReadOrder)> Callback) const
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	for (const FSharedMountedContainer& Container : Containers)
	{
		Callback(*Container, uint32(Container->Order));
	}
}

bool FIoStorePlatformFile::ShouldBeUsed(IPlatformFile* Inner, const TCHAR* CmdLine) const
{
	return UE::IoStore::Private::ShouldUseIoStorePlatformFile(*Inner, CmdLine);
}

bool FIoStorePlatformFile::Initialize(IPlatformFile* Inner, const TCHAR* CmdLine)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/PakFile"));
	check(Inner != nullptr);

	LowerLevel = Inner;

	if (!FIoDispatcher::IsInitialized())
	{
		UE_LOGF(LogPakFile, Error, "Failed to initialize I/O store platform file, the I/O dispatcher is not initialized");
		return false;
	}

	UE_LOGF(LogPakFile, Log, "Initializing I/O store platform file");

	if (UE::FPlatformIoDispatcher::TryGet() != nullptr)
	{
		IoDispatcherBackend = UE::IoStore::MakeFileIoDispatcherBackend();
	}
	else
	{
		IoDispatcherBackend = CreateIoDispatcherFileBackend();
	}
	PackageStoreBackend = MakeShared<FFilePackageStoreBackend>();

	FIoDispatcher& IoDispatcher = FIoDispatcher::Get();
	IoDispatcher.Mount(IoDispatcherBackend.ToSharedRef());
	FPackageStore::Get().Mount(PackageStoreBackend.ToSharedRef());
	SignatureErrorHandle = IoDispatcher.OnSignatureError().AddStatic(&UE::IoStore::Private::BroadcastSignatureError);

	const FString GlobalUTocPath = FString::Printf(TEXT("%sPaks/global.utoc"), *FPaths::ProjectContentDir());
	if (LowerLevel->FileExists(*GlobalUTocPath))
	{
		GlobalTimestamp = LowerLevel->GetTimeStamp(*GlobalUTocPath);

		TIoStatusOr<FIoContainerHeader> Status = IoDispatcherBackend->Mount(*GlobalUTocPath, 0, FGuid(), FAES::FAESKey());
		if (!Status.IsOk())
		{
			UE_LOGF(LogPakFile, Error, "Failed to mount global container '%ls', reason '%ls'", *GlobalUTocPath, *Status.Status().ToString());
			return false;
		}
	}

	if (GlobalTimestamp.GetTicks() <= 0)
	{
		GlobalTimestamp = FDateTime::Now();
	}

	bInitialized = true;

	//HACK: Components such as the install bundle manager and chunk installers find mountable files by the .pak extension.
	// Without .pak files the .utoc is the mountable file, so swap the extension until this platform file is destroyed.
	PreviousPakExt = FPakFileExt::Pak;
	FPakFileExt::Pak = FPakFileExt::ContainerToc;

	ConfigureStartupWildcards(CmdLine);
	MountContainers(GetStartupMountPakFiles(LowerLevel, CmdLine));

	FCoreDelegates::MountPak.BindRaw(this, &FIoStorePlatformFile::OnMountContainer);
	FCoreDelegates::OnMountAllPakFiles.BindRaw(this, &FIoStorePlatformFile::OnMountAllContainers);
	FCoreDelegates::OnUnmountPak.BindRaw(this, &FIoStorePlatformFile::OnUnmountContainer);
	FCoreDelegates::MountPaksEx.BindRaw(this, &FIoStorePlatformFile::OnMountContainersEx);
	FCoreDelegates::OnOptimizeMemoryUsageForMountedPaks.BindRaw(this, &FIoStorePlatformFile::OptimizeMemoryUsageForMountedPaks);
	OnKeyAddedHandle = UE::FEncryptionKeyManager::Get().OnKeyAdded().AddRaw(this, &FIoStorePlatformFile::OnEncryptionKeyAdded);

	return true;
}

IPlatformFile* FIoStorePlatformFile::GetLowerLevel()
{
	return LowerLevel;
}

void FIoStorePlatformFile::SetLowerLevel(IPlatformFile* NewLowerLevel)
{
	LowerLevel = NewLowerLevel;
}

const TCHAR* FIoStorePlatformFile::GetName() const
{
	return FPakPlatformFile::GetTypeName();
}

bool FIoStorePlatformFile::FileExists(const TCHAR* Filename)
{
	if (GetChunkSize(Filename) >= 0)
	{
		return true;
	}

	return IsNonPakFilenameAllowed(Filename) && LowerLevel->FileExists(Filename);
}

int64 FIoStorePlatformFile::FileSize(const TCHAR* Filename)
{
	if (const int64 Size = GetChunkSize(Filename); Size >= 0)
	{
		return Size;
	}

	return IsNonPakFilenameAllowed(Filename) ? LowerLevel->FileSize(Filename) : INDEX_NONE;
}

bool FIoStorePlatformFile::DeleteFile(const TCHAR* Filename)
{
	// Files in containers can never be deleted
	if (GetChunkSize(Filename) >= 0)
	{
		return false;
	}

	return IsNonPakFilenameAllowed(Filename) && LowerLevel->DeleteFile(Filename);
}

bool FIoStorePlatformFile::IsReadOnly(const TCHAR* Filename)
{
	if (GetChunkSize(Filename) >= 0)
	{
		return true;
	}

	return IsNonPakFilenameAllowed(Filename) && LowerLevel->IsReadOnly(Filename);
}

bool FIoStorePlatformFile::MoveFile(const TCHAR* To, const TCHAR* From)
{
	if (GetChunkSize(From) >= 0)
	{
		return false;
	}

	return IsNonPakFilenameAllowed(From) && LowerLevel->MoveFile(To, From);
}

bool FIoStorePlatformFile::SetReadOnly(const TCHAR* Filename, bool bNewReadOnlyValue)
{
	// Files in containers never change their read-only flag
	if (GetChunkSize(Filename) >= 0)
	{
		return bNewReadOnlyValue;
	}

	return IsNonPakFilenameAllowed(Filename) ? LowerLevel->SetReadOnly(Filename, bNewReadOnlyValue) : bNewReadOnlyValue;
}

FDateTime FIoStorePlatformFile::GetTimeStamp(const TCHAR* Filename)
{
	if (GetChunkSize(Filename) >= 0)
	{
		return GlobalTimestamp;
	}

	return IsNonPakFilenameAllowed(Filename) ? LowerLevel->GetTimeStamp(Filename) : FDateTime::MinValue();
}

void FIoStorePlatformFile::SetTimeStamp(const TCHAR* Filename, FDateTime DateTime)
{
	if (GetChunkSize(Filename) < 0 && IsNonPakFilenameAllowed(Filename))
	{
		LowerLevel->SetTimeStamp(Filename, DateTime);
	}
}

FDateTime FIoStorePlatformFile::GetAccessTimeStamp(const TCHAR* Filename)
{
	if (GetChunkSize(Filename) >= 0)
	{
		return GlobalTimestamp;
	}

	return IsNonPakFilenameAllowed(Filename) ? LowerLevel->GetAccessTimeStamp(Filename) : FDateTime::MinValue();
}

FString FIoStorePlatformFile::GetFilenameOnDisk(const TCHAR* Filename)
{
	if (GetChunkSize(Filename) >= 0)
	{
		return UE::IoStore::Private::MakeStandardPath(Filename);
	}

	return IsNonPakFilenameAllowed(Filename) ? LowerLevel->GetFilenameOnDisk(Filename) : FString(Filename);
}

IFileHandle* FIoStorePlatformFile::OpenRead(const TCHAR* Filename, bool bAllowWrite /*= false*/)
{
	FIoChunkId ChunkId;
	if (const int64 Size = GetChunkSize(Filename, ChunkId); Size >= 0)
	{
		UE_LOGF(LogPakFile, VeryVerbose, "Open read '%ls' (%lld Bytes)", Filename, Size);

		TIoStatusOr<UE::IoStore::FUniqueIoChunkReader> Status = IoDispatcherBackend->OpenChunkRead(ChunkId);
		if (!Status.IsOk())
		{
			UE_LOGF(LogPakFile, Warning, "Failed to open '%ls', reason '%ls'", Filename, *Status.Status().ToString());
			return nullptr;
		}

		return new UE::IoStore::Private::FIoStoreFileHandle(Status.ConsumeValueOrDie(), ChunkId);
	}

	return IsNonPakFilenameAllowed(Filename) ? LowerLevel->OpenRead(Filename, bAllowWrite) : nullptr;
}

IFileHandle* FIoStorePlatformFile::OpenWrite(const TCHAR* Filename, bool bAppend /*= false*/, bool bAllowRead /*= false*/)
{
	// Files in containers can never be written to
	if (GetChunkSize(Filename) >= 0)
	{
		return nullptr;
	}

	return LowerLevel->OpenWrite(Filename, bAppend, bAllowRead);
}

IAsyncReadFileHandle* FIoStorePlatformFile::OpenAsyncRead(const TCHAR* Filename, bool bAllowWrite /*= false*/)
{
	FIoChunkId ChunkId;
	if (const int64 Size = GetChunkSize(Filename, ChunkId); Size >= 0)
	{
		UE_LOGF(LogPakFile, VeryVerbose, "Open async read '%ls' (%lld Bytes)", Filename, Size);
		return new UE::IoStore::Private::FIoStoreAsyncReadFileHandle(IoDispatcherBackend.ToSharedRef(), ChunkId, Size);
	}

	return IsNonPakFilenameAllowed(Filename) ? LowerLevel->OpenAsyncRead(Filename, bAllowWrite) : nullptr;
}

FOpenMappedResult FIoStorePlatformFile::OpenMappedEx(const TCHAR* Filename, EOpenReadFlags OpenOptions /*= EOpenReadFlags::None*/, int64 MaximumSize /*= 0*/)
{
	FIoChunkId ChunkId;
	if (!UE::IoStore::Private::IsContainerFile(Filename) && GetChunkSize(Filename, ChunkId) >= 0)
	{
		// Some platforms map AllowWrite to a writable mapping, see FUnixPlatformFile::OpenMappedEx
		const bool bOpenForWrite = EnumHasAnyFlags(OpenOptions, EOpenReadFlags::AllowWrite);
		return OpenMappedChunk(Filename, ChunkId, bOpenForWrite, MaximumSize);
	}

	if (!IsNonPakFilenameAllowed(Filename))
	{
		return MakeError(FString::Printf(TEXT("Failed to open mapped file '%s'"), Filename));
	}

	return LowerLevel->OpenMappedEx(Filename, OpenOptions, MaximumSize);
}

FOpenMappedResult FIoStorePlatformFile::OpenMappedEx2(const TCHAR* Filename, EOpenMappedFlags OpenOptions /*= EOpenMappedFlags::None*/, int64 MaximumSize /*= 0*/)
{
	FIoChunkId ChunkId;
	if (!UE::IoStore::Private::IsContainerFile(Filename) && GetChunkSize(Filename, ChunkId) >= 0)
	{
		const bool bOpenForWrite = EnumHasAnyFlags(OpenOptions, EOpenMappedFlags::OpenForWrite);
		return OpenMappedChunk(Filename, ChunkId, bOpenForWrite, MaximumSize);
	}

	if (!IsNonPakFilenameAllowed(Filename))
	{
		return MakeError(FString::Printf(TEXT("Failed to open mapped file '%s'"), Filename));
	}

	return LowerLevel->OpenMappedEx2(Filename, OpenOptions, MaximumSize);
}

FOpenMappedResult FIoStorePlatformFile::OpenMappedChunk(const TCHAR* Filename, const FIoChunkId& ChunkId, bool bOpenForWrite, int64 MaximumSize)
{
	// Same rules as mapping a file in a .pak: read-only, and only when stored uncompressed and unencrypted.
	// IIoDispatcherBackend::OpenMapped rejects encrypted chunks but maps compressed chunks as is, so check here.
	// AllowDelete is not honored: the backend maps each partition once, with default flags, and shares that
	// mapping with bulk data. FPakPlatformFile likewise reuses one mapping per .pak opened with the first caller's flags.
	if (bOpenForWrite)
	{
		return MakeError(FString::Printf(TEXT("Can't map file '%s' in an I/O store container for write"), Filename));
	}

	UE::IoStore::FIoPhysicalFileLocation Location;
	if (!IoDispatcherBackend->GetPhysicalChunkLocation(ChunkId, Location))
	{
		return MakeError(FString::Printf(TEXT("Failed to resolve the container location of file '%s'"), Filename));
	}

	if (!Location.CompressionMethod.IsNone() || Location.bEncrypted)
	{
		return MakeError(FString::Printf(TEXT("Can't map compressed or encrypted file '%s'"), Filename));
	}

	const int64 ChunkSize = IntCastChecked<int64>(Location.Size);
	return MakeValue(new UE::IoStore::Private::FIoStoreMappedFileHandle(
		IoDispatcherBackend.ToSharedRef(),
		ChunkId,
		MaximumSize > 0 ? FMath::Min(MaximumSize, ChunkSize) : ChunkSize));
}

bool FIoStorePlatformFile::DirectoryExists(const TCHAR* Directory)
{
	if (DirectoryExistsInternal(Directory))
	{
		return true;
	}

	return LowerLevel->DirectoryExists(Directory);
}

bool FIoStorePlatformFile::CreateDirectory(const TCHAR* Directory)
{
	return LowerLevel->CreateDirectory(Directory);
}

bool FIoStorePlatformFile::DeleteDirectory(const TCHAR* Directory)
{
	// Directories in containers can never be deleted
	if (DirectoryExistsInternal(Directory))
	{
		return false;
	}

	return LowerLevel->DeleteDirectory(Directory);
}

FFileStatData FIoStorePlatformFile::GetStatData(const TCHAR* FilenameOrDirectory)
{
	if (const int64 Size = GetChunkSize(FilenameOrDirectory); Size >= 0)
	{
		return FFileStatData(GlobalTimestamp, GlobalTimestamp, GlobalTimestamp, Size, false, true);
	}

	if (DirectoryExistsInternal(FilenameOrDirectory))
	{
		return FFileStatData(GlobalTimestamp, GlobalTimestamp, GlobalTimestamp, -1, true, true);
	}

	return IsNonPakFilenameAllowed(FilenameOrDirectory) ? LowerLevel->GetStatData(FilenameOrDirectory) : FFileStatData();
}

bool FIoStorePlatformFile::IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor)
{
	const bool bRecurse = false;
	TSet<FString> Visited;
	if (!IterateDirectoryInternal(Directory, Visitor, bRecurse, Visited))
	{
		return false;
	}

	UE::IoStore::Private::FSkipVisitedDirectoryVisitor SkipVisited(Visitor, Visited);
	return LowerLevel->IterateDirectory(Directory, SkipVisited);
}

bool FIoStorePlatformFile::IterateDirectoryRecursively(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor)
{
	const bool bRecurse = true;
	TSet<FString> Visited;
	if (!IterateDirectoryInternal(Directory, Visitor, bRecurse, Visited))
	{
		return false;
	}

	UE::IoStore::Private::FSkipVisitedDirectoryVisitor SkipVisited(Visitor, Visited);
	return LowerLevel->IterateDirectoryRecursively(Directory, SkipVisited);
}

bool FIoStorePlatformFile::IterateDirectoryStat(const TCHAR* Directory, IPlatformFile::FDirectoryStatVisitor& Visitor)
{
	const bool bRecurse = false;
	TSet<FString> Visited;
	if (!IterateDirectoryStatInternal(Directory, Visitor, bRecurse, Visited))
	{
		return false;
	}

	UE::IoStore::Private::FSkipVisitedDirectoryStatVisitor SkipVisited(Visitor, Visited);
	return LowerLevel->IterateDirectoryStat(Directory, SkipVisited);
}

bool FIoStorePlatformFile::IterateDirectoryStatRecursively(const TCHAR* Directory, IPlatformFile::FDirectoryStatVisitor& Visitor)
{
	const bool bRecurse = true;
	TSet<FString> Visited;
	if (!IterateDirectoryStatInternal(Directory, Visitor, bRecurse, Visited))
	{
		return false;
	}

	UE::IoStore::Private::FSkipVisitedDirectoryStatVisitor SkipVisited(Visitor, Visited);
	return LowerLevel->IterateDirectoryStatRecursively(Directory, SkipVisited);
}

FString FIoStorePlatformFile::ConvertToAbsolutePathForExternalAppForRead(const TCHAR* Filename)
{
	return LowerLevel->ConvertToAbsolutePathForExternalAppForRead(Filename);
}

bool FIoStorePlatformFile::SendMessageToServer(const TCHAR* Message, IPlatformFile::IFileServerMessageHandler* Handler)
{
	return LowerLevel->SendMessageToServer(Message, Handler);
}

void FIoStorePlatformFile::GetIostoreContainerFilenames(const FString& InContainerName, TArray<FString>& OutFileList)
{
	if (FSharedMountedContainer Container = FindContainer(InContainerName))
	{
		FIoStoreReader IoStoreReader;
		if (IoStoreReader.Initialize(*FPaths::ChangeExtension(Container->Path, FString()), UE::FEncryptionKeyManager::Get().GetAllKeys()).IsOk())
		{
			UE::IoStore::Private::IterateDirectory(IoStoreReader.GetDirectoryIndexReader(), FIoDirectoryIndexHandle::RootDirectory(), FStringView(), true,
				[&OutFileList](FStringView RelativePath, bool bDirectory, uint32)
				{
					if (!bDirectory)
					{
						OutFileList.Emplace(RelativePath);
					}
					return true;
				});
		}
	}
}

void FIoStorePlatformFile::GetIostoreFilenamesByBlockIndex(const FString& InContainerName, const TArray<int32>& InBlockIndex, TArray<FString>& OutFileList)
{
	if (FSharedMountedContainer Container = FindContainer(InContainerName))
	{
		FIoStoreReader IoStoreReader;
		if (IoStoreReader.Initialize(*FPaths::ChangeExtension(Container->Path, FString()), UE::FEncryptionKeyManager::Get().GetAllKeys()).IsOk())
		{
			IoStoreReader.GetFilenamesByBlockIndex(InBlockIndex, OutFileList);
		}
	}
}

void FIoStorePlatformFile::ForeachPackageInIostore(TFunctionRef<bool(FName)> Predicate)
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	const TMap<FGuid, FAES::FAESKey> Keys = UE::FEncryptionKeyManager::Get().GetAllKeys();

	for (const FSharedMountedContainer& Container : Containers)
	{
		FIoStoreReader IoStoreReader;
		if (!IoStoreReader.Initialize(*FPaths::ChangeExtension(Container->Path, FString()), Keys).IsOk())
		{
			continue;
		}

		const FIoDirectoryIndexReader& DirectoryIndex = IoStoreReader.GetDirectoryIndexReader();
		const bool bContinue = UE::IoStore::Private::IterateDirectory(DirectoryIndex, FIoDirectoryIndexHandle::RootDirectory(), DirectoryIndex.GetMountPoint(), true,
			[&Predicate](FStringView Filename, bool bDirectory, uint32)
			{
				const FStringView Ext = FPathViews::GetExtension(Filename);
				if (bDirectory || (Ext != TEXTVIEW("umap") && Ext != TEXTVIEW("uasset")))
				{
					return true;
				}

				TStringBuilder<256> PackageNameBuilder;
				if (FPackageName::TryConvertFilenameToLongPackageName(Filename, PackageNameBuilder))
				{
					return Invoke(Predicate, FName(PackageNameBuilder.ToView()));
				}

				return true;
			});

		if (!bContinue)
		{
			return;
		}
	}
}

bool FIoStorePlatformFile::IterateDirectoryInternal(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor, bool bRecurse, TSet<FString>& OutVisited)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FIoStorePlatformFile::IterateDirectory);

	const FString StandardDirectory = UE::IoStore::Private::MakeStandardPath(Directory);
	const bool bCaseSensitive = false;

	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	for (const FSharedMountedContainer& Container : Containers)
	{
		const FIoDirectoryIndexReader& DirectoryIndex = *Container->DirectoryIndex;
		const FIoDirectoryIndexHandle Handle = UE::IoStore::Private::FindDirectory(DirectoryIndex, DirectoryIndex.GetMountPoint(), StandardDirectory, bCaseSensitive);
		if (!Handle.IsValid())
		{
			continue;
		}

		const bool bContinue = UE::IoStore::Private::IterateDirectory(DirectoryIndex, Handle, StandardDirectory, bRecurse,
			[&Visitor, &OutVisited](FStringView Path, bool bDirectory, uint32)
			{
				// Directories and files may exist in more than one container, only visit them once
				bool bAlreadyVisited = false;
				const FString PathString(Path);
				OutVisited.Add(PathString, &bAlreadyVisited);
				return bAlreadyVisited || Visitor.CallShouldVisitAndVisit(*PathString, bDirectory);
			});

		if (!bContinue)
		{
			return false;
		}
	}

	return true;
}

bool FIoStorePlatformFile::IterateDirectoryStatInternal(const TCHAR* Directory, IPlatformFile::FDirectoryStatVisitor& Visitor, bool bRecurse, TSet<FString>& OutVisited)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FIoStorePlatformFile::IterateDirectoryStat);

	const FString StandardDirectory = UE::IoStore::Private::MakeStandardPath(Directory);
	const bool bCaseSensitive = false;

	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	for (const FSharedMountedContainer& Container : Containers)
	{
		const FIoDirectoryIndexReader& DirectoryIndex = *Container->DirectoryIndex;
		const FIoDirectoryIndexHandle Handle = UE::IoStore::Private::FindDirectory(DirectoryIndex, DirectoryIndex.GetMountPoint(), StandardDirectory, bCaseSensitive);
		if (!Handle.IsValid())
		{
			continue;
		}

		const bool bContinue = UE::IoStore::Private::IterateDirectory(DirectoryIndex, Handle, StandardDirectory, bRecurse,
			[this, &Visitor, &OutVisited](FStringView Path, bool bDirectory, uint32)
			{
				// Directories and files may exist in more than one container, only visit them once
				bool bAlreadyVisited = false;
				const FString PathString(Path);
				OutVisited.Add(PathString, &bAlreadyVisited);
				if (bAlreadyVisited)
				{
					return true;
				}

				const int64 Size = bDirectory ? -1 : GetChunkSize(*PathString);
				return Visitor.CallShouldVisitAndVisit(*PathString, FFileStatData(GlobalTimestamp, GlobalTimestamp, GlobalTimestamp, Size, bDirectory, true));
			});

		if (!bContinue)
		{
			return false;
		}
	}

	return true;
}

bool FIoStorePlatformFile::DirectoryExistsInternal(const TCHAR* Directory)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FIoStorePlatformFile::DirectoryExists);

	const FString StandardDirectory = UE::IoStore::Private::MakeStandardPath(Directory);
	const bool bCaseSensitive = false;

	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	for (const FSharedMountedContainer& Container : Containers)
	{
		if (UE::IoStore::Private::FindDirectory(*Container->DirectoryIndex, Container->DirectoryIndex->GetMountPoint(), StandardDirectory, bCaseSensitive).IsValid())
		{
			return true;
		}
	}

	return false;
}

bool FIoStorePlatformFile::IsNonPakFilenameAllowed(const TCHAR* Filename) const
{
	return IsFilenameAllowedOutsidePakFiles(Filename, bHasMountedContainer.load(std::memory_order_relaxed));
}

int64 FIoStorePlatformFile::GetChunkSize(const FIoChunkId& ChunkId) const
{
	if (LIKELY(bInitialized))
	{
		if (TIoStatusOr<uint64> Status = IoDispatcherBackend->GetSizeForChunk(ChunkId); Status.IsOk())
		{
			return int64(Status.ConsumeValueOrDie());
		}
	}

	return -1;
}

int64 FIoStorePlatformFile::GetChunkSize(const TCHAR* Filename, FIoChunkId& OutChunkId) const
{
	OutChunkId = CreateExternalFileChunkId(UE::IoStore::Private::MakeStandardPath(Filename));
	return GetChunkSize(OutChunkId);
}

int64 FIoStorePlatformFile::GetChunkSize(const TCHAR* Filename) const
{
	FIoChunkId ChunkId;
	return GetChunkSize(Filename, ChunkId);
}

FIoStorePlatformFile::FSharedMountedContainer FIoStorePlatformFile::FindContainer(const FString& InContainerName)
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	for (const FSharedMountedContainer& Container : Containers)
	{
		if (FPaths::GetBaseFilename(Container->Path) == InContainerName)
		{
			return Container;
		}
	}

	return FSharedMountedContainer();
}

FIoStorePlatformFile::FSharedMountedContainer FIoStorePlatformFile::FindContainerContainingFile(const TCHAR* Filename)
{
	TArray<FSharedMountedContainer, TInlineAllocator<64>> Containers;
	MountedContainers.Get(Containers);

	const FString FilenameString(Filename);
	for (const FSharedMountedContainer& Container : Containers)
	{
		if (Container->PakContains(FilenameString))
		{
			return Container;
		}
	}

	return FSharedMountedContainer();
}

IPakFile* FIoStorePlatformFile::OnMountContainer(const FString& Path, int32 Order)
{
	TIoStatusOr<IPakFile*> Status = MountContainer(Path, Order, UE::IoStore::ETocMountOptions::None);
	return Status.IsOk() ? Status.ConsumeValueOrDie() : nullptr;
}

bool FIoStorePlatformFile::OnMountContainersEx(TArrayView<UE::FMountPaksExArgs> MountArgs)
{
	bool bMountedAnything = false;

	for (UE::FMountPaksExArgs& Args : MountArgs)
	{
		UE::IoStore::ETocMountOptions MountOptions = UE::IoStore::ETocMountOptions::None;
		if (EnumHasAnyFlags(Args.MountOptions.MountFlags, FPakMountOptions::EMountFlags::WithSoftReferences))
		{
			MountOptions |= UE::IoStore::ETocMountOptions::WithSoftReferences;
		}
		if (EnumHasAnyFlags(Args.MountOptions.MountFlags, FPakMountOptions::EMountFlags::SkipContainerFile))
		{
			MountOptions |= UE::IoStore::ETocMountOptions::FilesOnly;
		}

		TIoStatusOr<IPakFile*> MountStatus = MountContainer(Args.PakFilePath, Args.Order, MountOptions);
		const FIoStatus Status = MountStatus.Status();
		if (Status.IsOk())
		{
			Args.Result = MakeValue(UE::FMountPaksExArgs::FMountResult{ MountStatus.ConsumeValueOrDie() });
			bMountedAnything = true;
		}
		else if (Status.GetErrorCode() == EIoErrorCode::PendingEncryptionKey &&
			!EnumHasAnyFlags(Args.MountOptions.MountFlags, FPakMountOptions::EMountFlags::ReportDecryptionFailure))
		{
			// Not an error, the container is mounted when the encryption key becomes available
			Args.Result = MakeValue(UE::FMountPaksExArgs::FMountResult{ nullptr });
		}
		else
		{
			Args.Result = MakeError(UE::IoStore::ConvertError(Status));
		}
	}

	return bMountedAnything;
}

int32 FIoStorePlatformFile::OnMountAllContainers(const TArray<FString>& Directories)
{
	return MountAllContainers(Directories, TEXT("*"));
}

bool FIoStorePlatformFile::OnUnmountContainer(const FString& Path)
{
	return UnmountContainer(Path);
}

void FIoStorePlatformFile::OnEncryptionKeyAdded(const FGuid& KeyGuid, const FAES::FAESKey& Key)
{
	UE_LOGF(LogPakFile, Log, "Encryption key '%ls' available", *KeyGuid.ToString());

	TArray<FDeferredContainer> Containers;
	if (DeferredContainers.GetByEncryptionKey(KeyGuid, Containers))
	{
		for (FDeferredContainer& Container : Containers)
		{
			MountContainer(MoveTemp(Container.Toc), Key, Container.Path, Container.Order, Container.MountOptions);
		}
	}
}

TIoStatusOr<IPakFile*> FIoStorePlatformFile::MountContainer(const FString& Path, int32 Order, UE::IoStore::ETocMountOptions MountOptions)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/PakFile"));
	TRACE_CPUPROFILER_EVENT_SCOPE(FIoStorePlatformFile::MountContainer);

	if (!bInitialized)
	{
		return FIoStatus(EIoErrorCode::FileNotOpen);
	}

	if (FSharedMountedContainer Container = MountedContainers.GetByPath(Path))
	{
		UE_LOGF(LogPakFile, Log, "Container '%ls' already mounted", *Path);
		return static_cast<IPakFile*>(Container.GetReference());
	}

	const FString UTocPath = FPaths::ChangeExtension(Path, FPakFileExt::ContainerToc);
	const FString UCasPath = FPaths::ChangeExtension(Path, FPakFileExt::ContainerData);

	if (!LowerLevel->FileExists(*UTocPath))
	{
		UE_LOGF(LogPakFile, Error, "Mount container failed, '%ls' doesn't exist", *UTocPath);
		return FIoStatus(EIoErrorCode::NotFound);
	}

	if (!LowerLevel->FileExists(*UCasPath))
	{
		TIoStatusOr<FIoStoreTocHeader> MaybeHeader = UE::IoStore::TryReadIoContainerTocHeader(*UTocPath);
		const bool bIsDeletionOnlyPatch = MaybeHeader.IsOk()
			&& EnumHasAnyFlags(MaybeHeader.ValueOrDie().ContainerFlags, EIoContainerFlags::Patch)
			&& MaybeHeader.ValueOrDie().PartitionCount == 0;
		if (!bIsDeletionOnlyPatch)
		{
			UE_LOGF(LogPakFile, Log, "Skipping on demand container '%ls'", *UCasPath);
			return FIoStatus(EIoErrorCode::NotFound);
		}
	}

	if (Order == INDEX_NONE)
	{
		Order = GetPakOrderFromPakFilePath(Path);
	}
	Order += int32(GetPatchPakOrderOffset(Path));

	TUniquePtr<FIoStoreTocResource> Toc = MakeUnique<FIoStoreTocResource>();
	if (FIoStatus Status = FIoStoreTocResource::Read(*UTocPath, EIoStoreTocReadOptions::ReadDirectoryIndex, *Toc); !Status.IsOk())
	{
		UE_LOGF(LogPakFile, Error, "Mount container '%ls' failed, reason '%ls'", *UTocPath, *Status.ToString());
		return Status;
	}

	if (!EnumHasAnyFlags(Toc->Header.ContainerFlags, EIoContainerFlags::Encrypted))
	{
		return MountContainer(MoveTemp(Toc), FAES::FAESKey(), Path, Order, MountOptions);
	}

	const FGuid KeyGuid = Toc->Header.EncryptionKeyGuid;
	FAES::FAESKey Key;
	if (UE::FEncryptionKeyManager::Get().TryGetKey(KeyGuid, Key))
	{
		return MountContainer(MoveTemp(Toc), Key, Path, Order, MountOptions);
	}

	UE_LOGF(LogPakFile, Log, "Deferring container '%ls' until encryption key '%ls' becomes available", *Path, *KeyGuid.ToString());
	DeferredContainers.Add(FDeferredContainer
	{
		.Toc = MoveTemp(Toc),
		.Path = Path,
		.Order = Order,
		.MountOptions = MountOptions
	});

	return FIoStatus(EIoErrorCode::PendingEncryptionKey);
}

TIoStatusOr<IPakFile*> FIoStorePlatformFile::MountContainer(
	TUniquePtr<FIoStoreTocResource>&& Toc,
	const FAES::FAESKey& EncryptionKey,
	const FString& Path,
	int32 Order,
	UE::IoStore::ETocMountOptions MountOptions)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/PakFile"));

	const FString UTocPath = FPaths::ChangeExtension(Path, FPakFileExt::ContainerToc);

	TUniquePtr<FIoDirectoryIndexReader> DirectoryIndex = MakeUnique<FIoDirectoryIndexReader>();

	// Chunk IDs and the directory index are plaintext after this, for every TOC version
	if (EncryptionKey.IsValid())
	{
		if (FIoStatus Status = Toc->DecryptSections(EncryptionKey); !Status.IsOk())
		{
			UE_LOGF(LogPakFile, Error, "Mount container '%ls' failed, reason '%ls'", *UTocPath, *Status.ToString());
			return Status;
		}
	}

	if (EnumHasAnyFlags(Toc->Header.ContainerFlags, EIoContainerFlags::Indexed) && !Toc->DirectoryIndexBuffer.IsEmpty())
	{
		if (FIoStatus Status = DirectoryIndex->Initialize(Toc->DirectoryIndexBuffer, FAES::FAESKey()); !Status.IsOk())
		{
			UE_LOGF(LogPakFile, Error, "Mount container '%ls' failed, reason '%ls'", *UTocPath, *Status.ToString());
			return Status;
		}

		if (UE::IoStore::Private::GTrimIoStoreDirectoryIndex)
		{
			TUniquePtr<FIoDirectoryIndexReader> TrimmedDirectoryIndex = MakeUnique<FIoDirectoryIndexReader>();
			if (FIoStatus Status = UE::IoStore::Private::TrimIoStoreDirectoryIndex(*DirectoryIndex, Toc->ChunkIds, *TrimmedDirectoryIndex); !Status.IsOk())
			{
				UE_LOGF(LogPakFile, Error, "Mount container '%ls' failed, reason '%ls'", *UTocPath, *Status.ToString());
				return Status;
			}
			DirectoryIndex = MoveTemp(TrimmedDirectoryIndex);
		}
	}

	TIoStatusOr<FIoContainerHeader> MountStatus = IoDispatcherBackend->Mount(*UTocPath, Order, Toc->Header.EncryptionKeyGuid, EncryptionKey, MountOptions);
	if (!MountStatus.IsOk())
	{
		UE_LOGF(LogPakFile, Error, "Mount container '%ls' failed, reason '%ls'", *UTocPath, *MountStatus.Status().ToString());
		return MountStatus.Status();
	}

	TUniquePtr<FIoContainerHeader> ContainerHeader;
	if (!EnumHasAnyFlags(MountOptions, UE::IoStore::ETocMountOptions::FilesOnly))
	{
		ContainerHeader = MakeUnique<FIoContainerHeader>(MountStatus.ConsumeValueOrDie());
		PackageStoreBackend->Mount(ContainerHeader.Get(), uint32(Order));
	}

	const int32 ChunkIndex = FPlatformMisc::GetPakchunkIndexFromPakFile(Path);

	UE_LOGF(LogPakFile, Log, "Mounted container '%ls' (Order=%d, MountPoint='%ls', Options=(%ls))", *Path, Order, *DirectoryIndex->GetMountPoint(), LexToString(MountOptions));

	IPakFile* Container = MountedContainers.Add(MakeRefCount<FMountedContainer>(
		FString(Path),
		MoveTemp(ContainerHeader),
		MoveTemp(DirectoryIndex),
		ChunkIndex,
		Order));

	bHasMountedContainer.store(true, std::memory_order_relaxed);
	FCoreDelegates::GetOnPakFileMounted2().Broadcast(*Container);

	return Container;
}

bool FIoStorePlatformFile::UnmountContainer(const FString& Path)
{
	if (FSharedMountedContainer Container = MountedContainers.GetByPath(Path); Container.IsValid())
	{
		UE_LOGF(LogPakFile, Log, "Unmounting container '%ls'", *Path);

		// Pairs with the OnPakFileMounted2 broadcast in MountContainer, so listeners such as the shader library close what they opened for this container
		FCoreDelegates::GetOnPakFileUnmounting().Broadcast(*Container);

		if (Container->ContainerHeader.IsValid())
		{
			PackageStoreBackend->Unmount(Container->ContainerHeader.Get());
		}
		IoDispatcherBackend->Unmount(*FPaths::ChangeExtension(Container->Path, FPakFileExt::ContainerToc));
		MountedContainers.Remove(Container);

		return true;
	}

	return false;
}

int32 FIoStorePlatformFile::MountAllContainers(const TArray<FString>& Directories, const FString& WildCard)
{
	TArray<FString> ContainerFiles;
	FindAllPakFiles(LowerLevel, Directories, FPaths::ChangeExtension(WildCard, FPakFileExt::ContainerToc), ContainerFiles);

	return MountContainers(ContainerFiles);
}

int32 FIoStorePlatformFile::MountContainers(const TArray<FString>& ContainerFiles)
{
	int32 MountCount = 0;
	for (const FString& ContainerFile : ContainerFiles)
	{
		// The global container is mounted separately during initialization
		if (FPaths::GetBaseFilename(ContainerFile).Equals(TEXT("global"), ESearchCase::IgnoreCase))
		{
			continue;
		}

#if !WITH_EDITOR
		if (FPaths::GetBaseFilename(ContainerFile).EndsWith(FPackagePath::GetOptionalSegmentExtensionModifier()))
		{
			continue;
		}
#endif

		if (MountContainer(ContainerFile, INDEX_NONE, UE::IoStore::ETocMountOptions::None).IsOk())
		{
			++MountCount;
		}
	}

	return MountCount;
}

////////////////////////////////////////////////////////////////////////////////
TUniquePtr<FPakPlatformFile> MakeIoStorePlatformFile()
{
	return MakeUnique<FIoStorePlatformFile>();
}

bool ShouldUseIoStorePlatformFile()
{
	// Loose streaming needs FDefaultPakPlatformFile's runtime-only mounting; stale physical containers must not select a different implementation.
	return !UE::IsUsingZenLooseFileStreaming() && UE::IoStore::Private::ShouldUseIoStorePlatformFile(IPlatformFile::GetPlatformPhysical(), FCommandLine::Get());
}
