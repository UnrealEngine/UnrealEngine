// Copyright Epic Games, Inc. All Rights Reserved.

#include "GrpcClient.h"

#include "GrpcClientModule.h"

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

void FGrpcAsyncManager::Start()
{
	Thread = TUniquePtr<FRunnableThread>(FRunnableThread::Create(this, TEXT("GrpcAsyncManager")));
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
	}

	return 0;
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
