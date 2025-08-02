// Copyright Epic Games, Inc. All Rights Reserved.

#include "GrpcClient.h"

#include "GrpcClientModule.h"
#include "Containers/BackgroundableTicker.h"

const TCHAR* LexToString(EGrpcStatus Value)
{
	switch (Value)
	{
		case EGrpcStatus::Ok: return TEXT("Ok");
		case EGrpcStatus::Cancelled: return TEXT("Cancelled");
		default: checkNoEntry(); [[fallthrough]];
		case EGrpcStatus::Unknown: return TEXT("Unknown");
		case EGrpcStatus::InvalidArgument: return TEXT("InvalidArgument");
		case EGrpcStatus::DeadlineExceeded: return TEXT("DeadlineExceeded");
		case EGrpcStatus::NotFound: return TEXT("NotFound");
		case EGrpcStatus::AlreadyExists: return TEXT("AlreadyExists");
		case EGrpcStatus::PermissionDenied: return TEXT("PermissionDenied");
		case EGrpcStatus::ResourceExhausted: return TEXT("ResourceExhausted");
		case EGrpcStatus::FailedPrecondition: return TEXT("FailedPrecondition");
		case EGrpcStatus::Aborted: return TEXT("Aborted");
		case EGrpcStatus::OutOfRange: return TEXT("OutOfRange");
		case EGrpcStatus::Unimplemented: return TEXT("Unimplemented");
		case EGrpcStatus::Internal: return TEXT("Internal");
		case EGrpcStatus::Unavailable: return TEXT("Unavailable");
		case EGrpcStatus::DataLoss: return TEXT("DataLoss");
		case EGrpcStatus::Unauthenticated: return TEXT("Unauthenticated");
	}
}

FGrpcAsyncManager::FGrpcAsyncManager()
	: FTSTickerObjectBase(0.0f, FTSBackgroundableTicker::GetCoreTicker())
{
}

void FGrpcAsyncManager::Start()
{
	Thread.Reset(FRunnableThread::Create(this, TEXT("GrpcAsyncManager")));
}

grpc::CompletionQueue& FGrpcAsyncManager::GetCompletionQueue()
{
	return CompletionQueue;
}

uint32 FGrpcAsyncManager::Run()
{
	void* Tag;
	bool bOk;

	bIsRunning = true;
	while (bIsRunning)
	{
		if (CompletionQueue.Next(&Tag, &bOk))
		{
			HandleNext(Tag, bOk);
		}
	}

	return 0;
}

bool FGrpcAsyncManager::Tick(float DeltaTime)
{
	if (!Thread)
	{
		void *Tag;
		bool bOk;

		gpr_timespec Zero { 0, 0, GPR_CLOCK_MONOTONIC };
		while (true)
		{
			grpc::CompletionQueue::NextStatus Status = CompletionQueue.AsyncNext(&Tag, &bOk, Zero);
			if (Status != grpc::CompletionQueue::NextStatus::GOT_EVENT)
			{
				break;
			}

			HandleNext(Tag, bOk);
		}
	}

	return true;
}

void FGrpcAsyncManager::HandleNext(void *Tag, bool bOk)
{
	FGrpcTag* GrpcTag = static_cast<FGrpcTag*>(Tag);
	if (ActiveCalls.Contains(GrpcTag->Call))
	{
		TSharedPtr<FGrpcBaseCall> Call = ActiveCalls[GrpcTag->Call];
		Call->HandleNext(Tag, bOk);
	}
	else
	{
		UE_LOG(LogGrpcClient, Warning, TEXT("GrpcAsyncManager - Received Tag (%x) for unmapped call"), Tag);
	}
}

void FGrpcAsyncManager::Stop()
{
	bIsRunning = false;
	CompletionQueue.Shutdown();
}

void FGrpcAsyncManager::Exit()
{
	if (!bIsRunning)
	{
		return;
	}

	bIsRunning = false;
	CompletionQueue.Shutdown();

	Thread->WaitForCompletion();
}

