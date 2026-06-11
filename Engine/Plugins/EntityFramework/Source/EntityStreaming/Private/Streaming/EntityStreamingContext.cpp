// Copyright Epic Games, Inc. All Rights Reserved.

#include "Streaming/EntityStreamingContext.h"
#include "UObject/LinkerInstancingContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

FEntityStreamingContext::FEntityStreamingContext(const TArray<FAsyncLoadRequest>& InAsyncLoadRequests, const TCHAR* InContextName)
	: AsyncLoadRequests(InAsyncLoadRequests)
	, ContextName(InContextName)
{}

void FEntityStreamingContext::AsyncLoad(FAsyncLoadCompletionDelegate InCompletionDelegate, FAsyncLoadSerializedDelegate InSerializedDelegate, const FLinkerInstancingContext* InInstancingContext, uint32 InInitialBatchSize)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityStreamingContext::AsyncLoad);

	check(InitThreadId == MAX_uint32);
	InitThreadId = FPlatformTLS::GetCurrentThreadId();

	check(!CompletionDelegate.IsValid());
	if (InCompletionDelegate.Delegate.IsBound())
	{
		CompletionDelegate = MakeUnique<FAsyncLoadCompletionDelegate>(MoveTemp(InCompletionDelegate));
	}

	check(!SerializedDelegate.IsValid());
	if (InSerializedDelegate.Delegate.IsBound())
	{
		SerializedDelegate = MakeUnique<FAsyncLoadSerializedDelegate>(MoveTemp(InSerializedDelegate));
	}	

	check(!ProgressDelegate);
	ProgressDelegate = MakeShared<FLoadPackageAsyncProgressDelegate>(
		FLoadPackageAsyncProgressDelegate::DelegateType::CreateRaw(this, &FEntityStreamingContext::MakeProgress), 
		FLoadPackageAsyncProgressDelegate::BuildMask(EAsyncLoadingProgress::Serialized, EAsyncLoadingProgress::FullyLoaded, EAsyncLoadingProgress::Failed));

	InstancingContext = InInstancingContext;

	LoadedObjects.Reserve(AsyncLoadRequests.Num());

	while (KickNextLoadingRequest() && InInitialBatchSize)
	{
		if (!--InInitialBatchSize)
		{
			break;
		}
	}

	InitThreadId = MAX_uint32;
}

FEntityStreamingContext::~FEntityStreamingContext()
{
	if (MakeProgressHandle.IsValid())
	{
		check(IsInGameThread());

		FTSTicker::GetCoreTicker().RemoveTicker(MakeProgressHandle);
		MakeProgressHandle.Reset();
	}
}

void FEntityStreamingContext::Cancel()
{
	SetResult(EResult::Canceled);
}

void FEntityStreamingContext::MakeProgress(FLoadPackageAsyncProgressParams& InParams)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityStreamingContext::MakeProgress);

	// Wait until init thread has finished (could also be reentrant from initialization)
	while ((InitThreadId != MAX_uint32) && (InitThreadId != FPlatformTLS::GetCurrentThreadId()))
	{
		FPlatformProcess::Yield();
	}

	switch (InParams.ProgressType)
	{
	case EAsyncLoadingProgress::Serialized:
		check(NumSerializeRequests);

		LoadedPackages.Add(InParams.PackageName, InParams.LoadedPackage);

		ForEachObjectWithPackage(InParams.LoadedPackage, 
			[this](UObject* Object)
			{
				LoadedObjects.Add(Object);
				return true;
			}, EGetObjectsFlags::None);

		if (Result == EResult::Succeeded)
		{
			KickNextLoadingRequest();
		}

		if (!--NumSerializeRequests)
		{
			if (SerializedDelegate)
			{
				SerializedDelegate->Delegate.Execute(Result);
			}
		}

		break;

	case EAsyncLoadingProgress::FullyLoaded:
		check(LoadedObjects.Num());
		check(NumLoadingRequests);

		if (!--NumLoadingRequests && (AsyncLoadRequests.IsEmpty() || (Result != EResult::Succeeded)))
		{
			bIsCompleted = true;

			if (CompletionDelegate)
			{
				if (IsInGameThread())
				{
					CompletionDelegate->Delegate.Execute(Result);
				}
				else
				{
					check(!MakeProgressHandle.IsValid());

					MakeProgressHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("FEntityStreamingContext"), 0.0f,
						[this](float)
						{
							CompletionDelegate->Delegate.Execute(Result);
							MakeProgressHandle.Reset();
							return false;
						});
				}
			}
		}

		break;

	case EAsyncLoadingProgress::Failed:
		check(NumLoadingRequests);
		NumLoadingRequests--;
		SetResult(EResult::Failed);
		break;

	default:
		checkf(0, TEXT("Unexpected async loading progress type '%d'"), EnumToUnderlyingType(InParams.ProgressType));
		break;
	}
}

bool FEntityStreamingContext::KickNextLoadingRequest()
{
	if (AsyncLoadRequests.Num())
	{
		const FAsyncLoadRequest AsyncLoadRequest = AsyncLoadRequests.Pop(EAllowShrinking::No);

		NumLoadingRequests++;
		NumSerializeRequests++;

		const FName PackageToLoad = AsyncLoadRequest.PackageToLoad;
		const FName PackageName = (AsyncLoadRequest.bNeedInstancingContext && InstancingContext) ? InstancingContext->RemapPackage(PackageToLoad) : PackageToLoad;

		UPackage* ExistingPackage = nullptr;
		{
			FGCScopeGuard Guard;
			ExistingPackage = FindPackage(nullptr, *PackageName.ToString());
		}
		
		if (ExistingPackage && ExistingPackage->HasAllFlags(RF_WasLoaded))
		{
			FLoadPackageAsyncProgressParams SerializedParams
			{
				.PackageName = PackageName,
				.LoadedPackage = ExistingPackage,
				.ProgressType = EAsyncLoadingProgress::Serialized
			};

			MakeProgress(SerializedParams);

			FLoadPackageAsyncProgressParams FullyLoadedParams
			{
				.PackageName = PackageName,
				.LoadedPackage = ExistingPackage,
				.ProgressType = EAsyncLoadingProgress::FullyLoaded
			};

			MakeProgress(FullyLoadedParams);
		}
		else
		{
			FLoadPackageAsyncOptionalParams LoadPackageAsyncOptionalParams = 
			{
				.CustomPackageName = PackageName,
				.ProgressDelegate = ProgressDelegate,
				.PackageFlags = AsyncLoadRequest.PackageFlags,
#if WITH_EDITOR
				.PIEInstanceID = AsyncLoadRequest.PIEInstanceID,
#endif // WITH_EDITOR
				.InstancingContext = AsyncLoadRequest.bNeedInstancingContext ? InstancingContext : nullptr
			};

			LoadPackageAsync(PackageToLoad.ToString(), MoveTemp(LoadPackageAsyncOptionalParams));
		}
		return true;
	}

	return false;
}

void FEntityStreamingContext::SetResult(EResult InResult)
{
	for (;;)
	{
		EResult Expected = Result;
		if (Expected == EResult::Failed || Result.compare_exchange_weak(Expected, InResult))
		{
			break;
		}
	}
}

// ARO will be called once the loading thread has been suspended.
void FEntityStreamingContext::AddReferencedObjects(FReferenceCollector& InCollector)
{
	InCollector.AddReferencedObjects(LoadedObjects);
}

FString FEntityStreamingContext::GetReferencerName() const
{
	return ContextName;
}
