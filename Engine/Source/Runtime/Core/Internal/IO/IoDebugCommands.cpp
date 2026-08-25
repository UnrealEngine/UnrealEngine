// Copyright Epic Games, Inc. All Rights Reserved.

#include "IO/IoDebugCommands.h"

#if !UE_BUILD_SHIPPING
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "IO/IoDispatcher.h"
#include "IO/IoStatus.h"
#include "Misc/LazySingleton.h"

#include <atomic>

////////////////////////////////////////////////////////////////////////////////
class FIoDebugCommands final
	: public IIoDebugCommands
{
public:
					FIoDebugCommands();
					~FIoDebugCommands();
	virtual void	RegisterIoStore(const TCHAR* Name, FGetChunkIds&& GetChunkIds) override;
	virtual void 	UnregisterIoStore(const TCHAR* Name) override;

private:
	void			RunRequestTest(const TArray<FString>& Args);

	UE::FMutex					Mutex;
	TMap<FString, FGetChunkIds>	IoStores;
	TArray<IConsoleCommand*>	Cmds;
};

////////////////////////////////////////////////////////////////////////////////
FIoDebugCommands::FIoDebugCommands()
{
	Cmds.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("io.RunRequestTest"),
			TEXT("Usage: io.RunRequestTest <BackendName> <RequestCount> [Timeout]s"),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FIoDebugCommands::RunRequestTest),
			ECVF_Default));
}

FIoDebugCommands::~FIoDebugCommands()
{
	for (IConsoleCommand* Cmd : Cmds)
	{
		IConsoleManager::Get().UnregisterConsoleObject(Cmd);
	}
}

void FIoDebugCommands::RegisterIoStore(const TCHAR* Name, FGetChunkIds&& GetChunkIds)
{
	UE::TUniqueLock Lock(Mutex);
	if (ensureMsgf(!IoStores.Contains(Name), TEXT("IoStore '%s' is already registered"), Name))
	{
		IoStores.Add(Name, MoveTemp(GetChunkIds));
	}
}

void FIoDebugCommands::UnregisterIoStore(const TCHAR* Name)
{
	UE::TUniqueLock Lock(Mutex);
	IoStores.Remove(Name);
}

void FIoDebugCommands::RunRequestTest(const TArray<FString>& Args)
{
	if (Args.Num() < 2 || Args.Num() > 3)
	{
		UE_LOGF(LogIoDispatcher, Error, "Usage: io.RunRequestTest <BackendName> <RequestCount> [Timeout]s");
		return;
	}

	TArray<FIoChunkId> AllChunkIds;
	{
		UE::TUniqueLock Lock(Mutex);
		if (FGetChunkIds* GetChunkIds = IoStores.Find(Args[0]))
		{
			(*GetChunkIds)(AllChunkIds);
		}
	}

	float Timeout = -1.0;
	if (Args.Num() > 2)
	{
		Timeout = TCString<TCHAR>::Atof(*Args[2]);
	}

	TSet<FIoChunkId> UniqueChunkIds(AllChunkIds);
	AllChunkIds = UniqueChunkIds.Array();
	TConstArrayView<FIoChunkId> ChunkIds = AllChunkIds;

	if (ChunkIds.IsEmpty())
	{
		UE_LOGF(LogIoDispatcher, Error, "I/O store '%ls' failed to return any chunk IDs", *Args[0]);
		return;
	}

	struct FCtx
	{
		TArray<FIoRequest>		Requests;
		double					StartTime{0};
		std::atomic_uint64_t	ByteCount{0};
		std::atomic_uint32_t	OkCount{0};
		std::atomic_uint32_t	CancelCount{0};
		std::atomic_uint32_t	FailCount{0};
		std::atomic_bool		bDone{false};
	};

	TSharedPtr<FCtx> Ctx = MakeShared<FCtx>();
	const int32 Num = FMath::Clamp(TCString<TCHAR>::Atoi(*Args[1]), 1, ChunkIds.Num());
	TConstArrayView<FIoChunkId> ChunkIdsToRequest = ChunkIds.Left(Num);

	FIoBatch Batch;
	for (const FIoChunkId& ChunkId : ChunkIdsToRequest)
	{
		Ctx->Requests.Add(Batch.ReadWithCallback(
			ChunkId,
			FIoReadOptions(),
			IoDispatcherPriority_Medium,
			[Ctx](TIoStatusOr<FIoBuffer> Status)
			{
				const EIoErrorCode Err = Status.Status().GetErrorCode();
				switch (Err)
				{
				case EIoErrorCode::Ok:
				{
					FIoBuffer Buffer = Status.ConsumeValueOrDie();
					Ctx->OkCount.fetch_add(1);
					Ctx->ByteCount.fetch_add(Buffer.GetSize());
					break;
				}
				case EIoErrorCode::Cancelled:
					Ctx->CancelCount.fetch_add(1);
					break;
				default:
					Ctx->FailCount.fetch_add(1);
					break;
				}
			}));
	}

	UE_LOGF(LogIoDispatcher, Display, "Starting I/O request test");
	Ctx->StartTime = FPlatformTime::Seconds();
	Batch.IssueWithCallback([Ctx]()
	{
		Ctx->bDone				= true;
		const double Duration	= FPlatformTime::Seconds() - Ctx->StartTime;
		const double TotalMiB	= static_cast<double>(Ctx->ByteCount.load()) / (1024.0 * 1024.0);
		const double Rate		= Duration > 0.0 ? TotalMiB / Duration : 0.0;

		UE_LOGF(LogIoDispatcher, Display, "I/O request test completed, Duration=%.2lfs, Completed=%u, Cancelled=%u, Failed=%u, Data=%.2lf MiB, Rate=%.2lf MiB/s",
			Duration, Ctx->OkCount.load(), Ctx->CancelCount.load(), Ctx->FailCount.load(), TotalMiB, Rate);
	});

	if (Timeout > 0.0)
	{
		FTSTicker::GetCoreTicker().AddTicker(
			TEXT("IoDebugCommands"), Timeout, [Ctx, Timeout](float DeltaTime) mutable
			{
				if (Ctx->bDone.load() == false)
				{
					UE_LOGF(LogIoDispatcher, Display, "Cancelling I/O request test after %.2lfs", Timeout);
					for (FIoRequest& Req : Ctx->Requests)
					{
						Req.Cancel();
					}
				}

				return false;
			});
	}
}

////////////////////////////////////////////////////////////////////////////////
IIoDebugCommands& IIoDebugCommands::Get()
{
	return TLazySingleton<FIoDebugCommands>::Get();
}

#endif //!UE_BUILD_SHIPPING
