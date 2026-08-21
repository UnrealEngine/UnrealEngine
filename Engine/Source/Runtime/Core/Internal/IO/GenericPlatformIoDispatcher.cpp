// Copyright Epic Games, Inc. All Rights Reserved.

#include "IO/GenericPlatformIoDispatcher.h"

#include "Async/UniqueLock.h"
#include "HAL/Event.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "IO/IoDispatcherConfig.h"
#include "IO/PlatformIoDispatcher.h"
#include "IO/PlatformIoDispatcherBase.h"

namespace UE
{

////////////////////////////////////////////////////////////////////////////////
class FGenericPlatformIoDispatcher final
	: public FPlatformIoDispatcherBase
{
	struct FFileHandle
	{
		bool					IsValid() const		{ return Handle.IsValid(); }
		bool					IsWriteable() const { return EnumHasAnyFlags(Flags, EIoOpenFileReadFlags::AllowWrite); }
		bool					IsReadOnly() const	{ return IsWriteable() == false; }

		TUniquePtr<IFileHandle> Handle;
		FString					Filename;
		int64					FileSize = -1;
		uint32					FileId = 0;
		EIoOpenFileReadFlags	Flags = EIoOpenFileReadFlags::None;
	};

public:
										FGenericPlatformIoDispatcher(FPlatformIoDispatcherCreateParams&& Params);
										~FGenericPlatformIoDispatcher();

	// IPlatformIoDispatcher
	virtual TIoStatusOr<FIoFileHandle>	OpenFileRead(const TCHAR* Filename, const FIoOpenFileReadParams& Params, FIoFileStat* OutStat = nullptr) override;
	virtual FIoStatus					CloseFile(FIoFileHandle FileHandle) override;

private:
	// FPlatformIoDispatcherBase
	virtual FIoStatus					OnInitialize() override final;
	virtual bool						Tick() override final;
	virtual uint32						OnIoThreadEntry() override final;
	virtual void						OnWakeUp() override final;
	virtual FIoPlatformFileInfo			GetPlatformFileInfo(FIoFileHandle FileHandle) override final;

	bool								ProcessFileIo(bool& bOutWaitingForMemory);
	FEventRef							WakeUpEvent;
};

////////////////////////////////////////////////////////////////////////////////
FGenericPlatformIoDispatcher::FGenericPlatformIoDispatcher(FPlatformIoDispatcherCreateParams&& Params)
	: FPlatformIoDispatcherBase(MoveTemp(Params))
{
}

FGenericPlatformIoDispatcher::~FGenericPlatformIoDispatcher()
{
	bStopRequested = true;
	if (Thread.IsValid())
	{
		WakeUpEvent->Trigger();
		Thread.Reset();
	}
}

TIoStatusOr<FIoFileHandle> FGenericPlatformIoDispatcher::OpenFileRead(const TCHAR* Filename, const FIoOpenFileReadParams& Params, FIoFileStat* OutStat)
{
	IPlatformFile& Ipf = IPlatformFile::GetPlatformPhysical();

	TUniquePtr<FFileHandle> FileHandle	= MakeUnique<FFileHandle>();
	FileHandle->Filename				= FString(Filename);
	FileHandle->FileSize				= Ipf.FileSize(Filename);
	FileHandle->FileId					= GetNextFileId();
	FileHandle->Flags					= Params.Flags;
	check(FileHandle->FileId > 0);

	if (FileHandle->FileSize < 0)
	{
		return FIoStatus(EIoErrorCode::NotFound);
	}

	const bool bAllowWrite = EnumHasAnyFlags(Params.Flags, EIoOpenFileReadFlags::AllowWrite);
	UE_LOGF(LogPlatformIoDispatcher, Verbose, "Opening file, Filename='%ls', Mode=%s",
		*FileHandle->Filename, bAllowWrite ? "Read/Write" : "ReadOnly");

	const IPlatformFile::EOpenReadFlags OpenReadFlags = bAllowWrite ? IPlatformFile::EOpenReadFlags::AllowWrite : IPlatformFile::EOpenReadFlags::None;
	FFileOpenResult OpenReadResult = Ipf.OpenReadNoBuffering(Filename, OpenReadFlags);
	if (OpenReadResult.HasError())
	{
		return FIoStatus(EIoErrorCode::FileOpenFailed, OpenReadResult.GetError().GetMessage());
	}

	FileHandle->Handle = OpenReadResult.StealValue();
	check(FileHandle->Handle.IsValid());

	if (OutStat != nullptr)
	{
		OutStat->FileSize = FileHandle->FileSize;
	}

	return FIoFileHandle(UPTRINT(FileHandle.Release()));
}

FIoStatus FGenericPlatformIoDispatcher::CloseFile(FIoFileHandle FileHandle)
{
	if (FileHandle.IsValid())
	{
		TUniquePtr<FFileHandle> InternalHandle(reinterpret_cast<FFileHandle*>(FileHandle.Value()));
		const bool bAllowWrite = EnumHasAnyFlags(InternalHandle->Flags, EIoOpenFileReadFlags::AllowWrite);
		UE_LOGF(LogPlatformIoDispatcher, Verbose, "Closing file, Filename='%ls', Mode=%s",
			*InternalHandle->Filename, bAllowWrite ? "Read/Write" : "ReadOnly");

		return FIoStatus::Ok;
	}

	return FIoStatus(EIoErrorCode::FileNotOpen);
}

FIoStatus FGenericPlatformIoDispatcher::OnInitialize()
{
	FileBlockSize								= (GIoDispatcherBufferSizeKB > 0 ? uint32(GIoDispatcherBufferSizeKB) << 10 : 256 << 10);
	const bool bSortByOffset					= GIoDispatcherSortRequestsByOffset > 0;
	const uint32 DefaultCompressionBlockSize	= 64 << 10;

	UE_LOGF(LogPlatformIoDispatcher, Log, "Initializing, Platform='%ls', ReadSize=%dKB, ReadMemory=%dMB, FileCache=%dMB, RequestSorting=%ls, MaxConcurrentDecodeJobs=%d",
		TEXT("Generic"), GIoDispatcherBufferSizeKB, GIoDispatcherBufferMemoryMB, GIoDispatcherCacheSizeMB, bSortByOffset ? TEXT("ByOffset") : TEXT("BySeqNo"), GIoDispatcherDecompressionWorkerCount);

	ChunkBlockMemoryPool.Initialize(GIoDispatcherDecompressionWorkerCount + 1, DefaultCompressionBlockSize);
	FileBlockMemoryPool.Initialize(FileBlockSize, GIoDispatcherBufferMemoryMB << 20, GIoDispatcherBufferAlignment); 
	FileBlockCache.Initialize(FileBlockSize, uint64(GIoDispatcherCacheSizeMB) << 20);
	IoQueue.SortByOffset(bSortByOffset);

	return FIoStatus::Ok;
}

bool FGenericPlatformIoDispatcher::Tick()
{
	// Only called in single threaded mode
	bool bDidSomething = false;
	for (;;)
	{
		bool bWaitingForMemory = false;
		if (ProcessFileIo(bWaitingForMemory) == false)
		{
			break;
		}
		bDidSomething = true;
	}

	return bDidSomething;
}

uint32 FGenericPlatformIoDispatcher::OnIoThreadEntry()
{
	for(;;)
	{
		bool bWaitingForMemory = false;
		const bool bDidSomething = ProcessFileIo(bWaitingForMemory);
		if (bDidSomething == false)
		{
			if (bStopRequested)
			{
				break;
			}
			{
				if (bWaitingForMemory)
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(WaitingForMemory);
					WakeUpEvent->Wait();
				}
				else
				{
					WakeUpEvent->Wait();
				}
			}
		}
	}

	return 0;
}

void FGenericPlatformIoDispatcher::OnWakeUp()
{
	WakeUpEvent->Trigger();
}

bool FGenericPlatformIoDispatcher::ProcessFileIo(bool& bOutWaitingForMemory)
{
	bOutWaitingForMemory					= false;
	FIoFileBlockRequest* FileBlockRequest	= nullptr;
	{
		UE::TUniqueLock QueueLock(IoQueue);
		if (FIoFileBlockRequest* NextPending = IoQueue.Peek(); NextPending != nullptr)
		{
			if (NextPending->ErrorCode == EIoErrorCode::Cancelled)
			{
				FileBlockRequest = IoQueue.Dequeue();
			}
			else
			{
				NextPending->Buffer = FileBlockMemoryPool.Alloc(NextPending->BufferHandle);
				if (NextPending->BufferHandle.IsValid())
				{
					FileBlockRequest = IoQueue.Dequeue();
				}
				else
				{
					bOutWaitingForMemory = true;
				}
			}
		}
	}

	if (FileBlockRequest == nullptr)
	{
		return false;
	}
	check(FileBlockRequest->Size > 0);
	check(FileBlockRequest->EncodedBlockRequests.IsEmpty() == false);
	check(FileBlockRequest->QueueStatus == FIoFileBlockRequest::EQueueStatus::Dequeued);

	if (FileBlockRequest->ErrorCode != EIoErrorCode::Cancelled)
	{
		FileBlockRequest->ErrorCode = EIoErrorCode::Ok;
		if (FileBlockCache.Get(*FileBlockRequest) == false)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ReadBlockFromFile);

			FFileHandle&	FileHandle = *reinterpret_cast<FFileHandle*>(FileBlockRequest->FileHandle.Value());
			int32			RetryCount = 0;

			if (FileHandle.IsWriteable())
			{
				if (FileHandle.FileSize < int64(FileBlockRequest->FileOffset + FileBlockRequest->Size))
				{
					UE_LOGF(LogPlatformIoDispatcher, Log, "Reopening file, Filename='%ls', Mode=Read/Write", *FileHandle.Filename);

					IPlatformFile& Ipf = IPlatformFile::GetPlatformPhysical();
					FFileOpenResult OpenReadResult = Ipf.OpenReadNoBuffering(*FileHandle.Filename, IPlatformFile::EOpenReadFlags::AllowWrite);
					while (OpenReadResult.HasError() && RetryCount++ < 5)
					{
						FPlatformProcess::SleepNoStats(0.005f);
						OpenReadResult = Ipf.OpenReadNoBuffering(*FileHandle.Filename, IPlatformFile::EOpenReadFlags::AllowWrite);
					}

					if (OpenReadResult.HasValue())
					{
						FileHandle.Handle	= OpenReadResult.StealValue();
						FileHandle.FileSize = FileHandle.Handle->Size();
					}
					else
					{
						UE_LOGF(LogPlatformIoDispatcher, Error, "Failed to re-open file '%ls', reason '%ls'",
							*FileHandle.Filename, *OpenReadResult.GetError().GetMessage());

						FileBlockRequest->ErrorCode = EIoErrorCode::FileOpenFailed;
						EnqueueCompletedFileBlock(*FileBlockRequest);
						return true;
					}
				}
			}

			Stats.OnFileBlockReadStarted(*FileBlockRequest);
			FileBlockRequest->ErrorCode = EIoErrorCode::ReadError;
			RetryCount					= 0;

			while (RetryCount++ < 10)
			{
				if (FileHandle.Handle->Seek(int64(FileBlockRequest->FileOffset)) == false)
				{
					UE_LOGF(LogPlatformIoDispatcher, Warning, "File seek failed, Filename='%ls', Offset=%lld",
						*FileHandle.Filename, int64(FileBlockRequest->FileOffset));
					continue;
				}
				if (FileHandle.Handle->Read(reinterpret_cast<uint8*>(FileBlockRequest->Buffer), int64(FileBlockRequest->Size)) == false)
				{
					UE_LOGF(LogPlatformIoDispatcher, Warning, "File read failed, Filename='%ls', Offset=%lld, Size=%lld",
						*FileHandle.Filename, int64(FileBlockRequest->FileOffset), int64(FileBlockRequest->Size));
					continue;
				}
				FileBlockRequest->ErrorCode = EIoErrorCode::Ok;
				FileBlockCache.Put(*FileBlockRequest);
				break;
			}
			Stats.OnFileBlockReadCompleted(*FileBlockRequest);
		}
	}

	EnqueueCompletedFileBlock(*FileBlockRequest);

	return true;
}

FIoPlatformFileInfo FGenericPlatformIoDispatcher::GetPlatformFileInfo(FIoFileHandle FileHandle)
{
	if (FFileHandle* InternalHandle = reinterpret_cast<FFileHandle*>(FileHandle.Value()))
	{
		if (InternalHandle->IsReadOnly())
		{
			return FIoPlatformFileInfo
			{
				.FileSize	= InternalHandle->FileSize,
				.FileId		= InternalHandle->FileId
			};
		}

		// For writeable files we need to query the current size in order
		// to get the correct size of the last file block request. The internal
		// state of the file handle will be updated on the platform I/O dispatcher thread.
		IPlatformFile& Ipf = IPlatformFile::GetPlatformPhysical();
		FIoPlatformFileInfo FileInfo
		{
			.FileSize	= Ipf.FileSize(*InternalHandle->Filename),
			.FileId		= InternalHandle->FileId
		};

		for (int32 Attempt = 0, MaxAttempts = 5; Attempt < MaxAttempts && FileInfo.FileSize < 0; ++Attempt)
		{
			FPlatformProcess::SleepNoStats(0.005f);
			FileInfo.FileSize = Ipf.FileSize(*InternalHandle->Filename);
		}
		UE_CLOGF(FileInfo.FileSize < 0, LogPlatformIoDispatcher, Error, "Failed to retreive current file size for writeable file, Filename='%ls'", *InternalHandle->Filename);

		return FileInfo;
	}
	
	return FIoPlatformFileInfo{};
}

////////////////////////////////////////////////////////////////////////////////
TUniquePtr<IPlatformIoDispatcher> FGenericPlatformIoDispatcherFactory::Create(FPlatformIoDispatcherCreateParams&& Params)
{
	return MakeUnique<FGenericPlatformIoDispatcher>(MoveTemp(Params));
}

////////////////////////////////////////////////////////////////////////////////
TUniquePtr<IPlatformIoDispatcher> MakeGenericPlatformIoDispatcher(FPlatformIoDispatcherCreateParams&& Params)
{
	return MakeUnique<FGenericPlatformIoDispatcher>(MoveTemp(Params));
}

} // namespace UE
