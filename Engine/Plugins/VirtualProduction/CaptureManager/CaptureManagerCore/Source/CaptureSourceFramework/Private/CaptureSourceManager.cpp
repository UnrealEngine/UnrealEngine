// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureSourceManager.h"

#include "CaptureSourceFrameworkLog.h"
#include "Async/Monitor.h"

DEFINE_LOG_CATEGORY(LogCaptureSourceManager);

namespace UE::CaptureManager
{

FCaptureSourceManager::FCaptureSourceManager()
{
}

FCaptureSourceHandle FCaptureSourceManager::GetCaptureSource(FCaptureSourceId InCaptureSourceId) const
{
	if (const TUniquePtr<FCaptureSource>* CaptureSource = CaptureSources.Find(InCaptureSourceId))
	{
		return FCaptureSourceHandle(CaptureSource->Get());
	}

	return nullptr;
}

TArray<FCaptureSourceId> FCaptureSourceManager::GetCaptureSourceIds() const
{
	TArray<FCaptureSourceId> CaptureSourceIds;
	CaptureSourceIds.Reserve(CaptureSources.Num());

	CaptureSources.GetKeys(CaptureSourceIds);

	return CaptureSourceIds;
}

void FCaptureSourceManager::RemoveCaptureSource(FCaptureSourceId InCaptureSourceId)
{
	CaptureSources.Remove(InCaptureSourceId);
}

void FCaptureSourceManager::DiscoverCaptureSources(FDiscoverCallback InCallback)
{
	TSharedPtr<FCallbackSynchronizer> CallbackSynchronizer = FCallbackSynchronizer::Create();

	TSharedPtr<FMonitor<TArray<FCaptureSourceResult>>> Collector
		= MakeShared<FMonitor<TArray<FCaptureSourceResult>>>();

	for (const TPair<FString, TUniquePtr<FCaptureSourceFactory>>& CaptureSourceFactoryPair : CaptureSourceFactoryList)
	{
		const TUniquePtr<FCaptureSourceFactory>& CaptureSourceFactory = CaptureSourceFactoryPair.Value;

		auto Callback = CallbackSynchronizer->CreateCallback(
			[this, CaptureSourceFactoryId = CaptureSourceFactory->GetCaptureSourceFactoryId(), Collector = Collector.Get()](TArray<FCaptureSourceFactory::FCaptureSourceResult> InCaptureSourceResults)
		{
			for (FCaptureSourceFactory::FCaptureSourceResult& CaptureSourceResult : InCaptureSourceResults)
			{
				if (CaptureSourceResult.IsValid())
				{
					FCaptureSourceId Id = CurrentCaptureSourceId++;
					CaptureSources.Emplace(Id, CaptureSourceResult.StealValue());

					(*Collector)->Emplace(MakeValue(Id));
				}
				else
				{
					FCaptureSourceError Error = CaptureSourceResult.StealError();
					UE_LOG(LogCaptureSourceManager, Error, TEXT("Failed to create a capture source %s: %s"), *CaptureSourceFactoryId, *Error.GetMessage());

					(*Collector)->Emplace(MakeError(MoveTemp(Error)));
				}
			}
		});

		FCaptureVoidResult Result = CaptureSourceFactory->Discover(FCaptureSourceFactory::FDiscoverCallback::CreateLambda(MoveTemp(Callback)));

		if (Result.HasError())
		{
			UE_LOG(LogCaptureSourceManager, Error, TEXT("Failed to start discovery process for %s: %s"), *CaptureSourceFactory->GetCaptureSourceFactoryId(), *Result.GetError().GetMessage());
		}
	}

	CallbackSynchronizer->AfterAll(
		FCallbackSynchronizer::FAfterAllDelegate::CreateLambda([this, UserCallback = MoveTemp(InCallback), Collector = MoveTemp(Collector)]()
	{
		UserCallback.ExecuteIfBound(Collector->Claim());
	}), true);
}

void FCaptureSourceManager::DiscoverCaptureSourcesForFactory(FString InCaptureSourceFactoryId, FDiscoverCallback InCallback)
{
	check(CaptureSourceFactoryList.Contains(InCaptureSourceFactoryId));

	const TUniquePtr<FCaptureSourceFactory>& CaptureSourceFactory = CaptureSourceFactoryList[InCaptureSourceFactoryId];

	FCaptureSourceFactory::FDiscoverCallback Callback =
		FCaptureSourceFactory::FDiscoverCallback::CreateLambda(
			[this, InCaptureSourceFactoryId, UserCallback = MoveTemp(InCallback)](TArray<FCaptureSourceFactory::FCaptureSourceResult> InCaptureSourceResults)
	{
		TArray<FCaptureSourceResult> CaptureSourceIds;
		for (FCaptureSourceFactory::FCaptureSourceResult& CaptureSourceResult : InCaptureSourceResults)
		{
			if (CaptureSourceResult.IsValid())
			{
				FCaptureSourceId Id = CurrentCaptureSourceId++;
				CaptureSources.Emplace(Id, CaptureSourceResult.StealValue());

				CaptureSourceIds.Emplace(MakeValue(Id));
			}
			else
			{
				FCaptureSourceError Error = CaptureSourceResult.StealError();
				UE_LOG(LogCaptureSourceManager, Error, TEXT("Failed to create a capture source %s: %s"), *InCaptureSourceFactoryId, *Error.GetMessage());

				CaptureSourceIds.Emplace(MakeError(MoveTemp(Error)));
			}
		}

		UserCallback.ExecuteIfBound(MoveTemp(CaptureSourceIds));
	});

	FCaptureVoidResult Result = CaptureSourceFactory->Discover(MoveTemp(Callback));

	if (Result.HasError())
	{
		UE_LOG(LogCaptureSourceManager, Error, TEXT("Failed to start discovery process for %s: %s"), *InCaptureSourceFactoryId, *Result.GetError().GetMessage());
	}
}

void FCaptureSourceManager::RegisterCaptureSourceFactory(TUniquePtr<FCaptureSourceFactory> InCaptureSourceFactory)
{
	FString CaptureSourceFactoryId = InCaptureSourceFactory->GetCaptureSourceFactoryId();
	CaptureSourceFactoryList.Emplace(MoveTemp(CaptureSourceFactoryId), MoveTemp(InCaptureSourceFactory));
}

TValueOrError<FCaptureSourceDescriptor, void> FCaptureSourceManager::FindCaptureSourceFactory(const FString& InCaptureSourceFactoryId) const
{
	if (const TUniquePtr<FCaptureSourceFactory>* Factory = CaptureSourceFactoryList.Find(InCaptureSourceFactoryId))
	{
		return MakeValue((*Factory)->CreateCaptureSourceDescriptor());
	}

	return MakeError();
}

TArray<FCaptureSourceDescriptor> FCaptureSourceManager::GetCaptureSourceFactoryList()
{
	TArray<FCaptureSourceDescriptor> Descriptors;
	Descriptors.Reserve(CaptureSourceFactoryList.Num());

	for (const TPair<FString, TUniquePtr<FCaptureSourceFactory>>& CaptureSourceFactory : CaptureSourceFactoryList)
	{
		Descriptors.Add(CaptureSourceFactory.Value->CreateCaptureSourceDescriptor());
	}

	return Descriptors;
}

FCaptureSourceManager::FCaptureSourceResult FCaptureSourceManager::CreateCaptureSource(FString InCaptureSourceFactoryId, FString InName, TMap<FString, FPropertyValue> InCreationParamsValue)
{
	TUniquePtr<FCaptureSourceFactory>* CaptureSourceFactory = CaptureSourceFactoryList.Find(InCaptureSourceFactoryId);

	if (!CaptureSourceFactory)
	{
		FString Message = FString::Format(TEXT("Could not create Capture Source. Capture Source Factory \"{0}\" doesn't exist"), { *InName });
		return MakeError(FCaptureSourceError(ECaptureSourceError::NotFound, Message));
	}

	FCaptureSourceFactory::FCaptureSourceResult CaptureSourceResult = (*CaptureSourceFactory)->CreateCaptureSource(InName, MoveTemp(InCreationParamsValue));

	if (CaptureSourceResult.IsValid())
	{
		FCaptureSourceId Id = CurrentCaptureSourceId++;
		CaptureSources.Emplace(Id, CaptureSourceResult.StealValue());

		return MakeValue(Id);
	}
	else
	{
		return MakeError(CaptureSourceResult.StealError());
	}
}

FString FCaptureSourceManager::GetCaptureSourceFactoryById(FCaptureSourceId InCaptureSourceId)
{
	check(CaptureSources.Contains(InCaptureSourceId));
	return CaptureSources[InCaptureSourceId]->GetCaptureSourceFactoryId();
}

}