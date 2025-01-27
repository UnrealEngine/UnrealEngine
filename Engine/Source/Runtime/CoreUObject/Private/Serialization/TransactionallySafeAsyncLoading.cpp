// Copyright Epic Games, Inc. All Rights Reserved.

#include "Serialization/TransactionallySafeAsyncLoading.h"
#include "Serialization/AsyncPackageLoader.h"
#include "AutoRTFM/AutoRTFM.h"
#include "Containers/Map.h"
#include "UObject/LinkerInstancingContext.h"

class FTransactionallySafeAsyncPackageLoader final : public IAsyncPackageLoader
{
public:
	FTransactionallySafeAsyncPackageLoader(IAsyncPackageLoader* const InWrappedPackageLoader) : WrappedPackageLoader(InWrappedPackageLoader) {}

	virtual ~FTransactionallySafeAsyncPackageLoader()
	{
		delete WrappedPackageLoader;
	}

	void InitializeLoading() override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->InitializeLoading();
	}

	void ShutdownLoading() override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->ShutdownLoading();
	}

	void StartThread() override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->StartThread();
	}

	bool ShouldAlwaysLoadPackageAsync(const FPackagePath& PackagePath) override
	{
		return AutoRTFM::IsClosed() || WrappedPackageLoader->ShouldAlwaysLoadPackageAsync(PackagePath);
	}

	int32 LoadPackage(
			const FPackagePath& PackagePath,
			FName CustomPackageName,
			FLoadPackageAsyncDelegate InCompletionDelegate,
			EPackageFlags InPackageFlags,
			int32 InPIEInstanceID,
			int32 InPackagePriority,
			const FLinkerInstancingContext* InInstancingContext,
			uint32 InLoadFlags) override
	{
		if (AutoRTFM::IsClosed())
		{
			FString PackagePathAsString = PackagePath.GetDebugNameWithExtension();
			FMapPayload* const Payload = RetriedPackageCache.Find(PackagePathAsString);
			if (!Payload)
			{
				// We do not have the package cached and ready to be used in a
				// transaction. So we need to do the expensive (but necessary)
				// operation of retrying the transaction, and loading the
				// package in the gap between the initial transaction aborting
				// and the retried one beginning.
				AutoRTFM::Open([&]
				{
					FPackagePath PackagePathClone = PackagePath;
					FName CustomPackageNameClone = FName(CustomPackageName.ToString());
					TSharedPtr<FLinkerInstancingContext> LinkerInstancingContextClone;

					if (InInstancingContext)
					{
						LinkerInstancingContextClone = MakeShared<FLinkerInstancingContext>(FLinkerInstancingContext::DuplicateContext(*InInstancingContext));
					}

					const AutoRTFM::EContextStatus Status = AutoRTFM::Close([&]
					{
						AutoRTFM::CascadingRetryTransaction([this, PackagePathClone, PackagePathAsString, CustomPackageNameClone, InPackageFlags, InPIEInstanceID, InPackagePriority, LinkerInstancingContextClone = ::MoveTemp(LinkerInstancingContextClone), InLoadFlags]
						{
							UE_LOG(LogStreaming, Display, TEXT("A call to LoadPackage within a transaction is causing Verse to abort and retry."));

							FLoadPackageAsyncDelegate CompletionDelegate;
							CompletionDelegate.BindLambda([this, PackagePathAsString](const FName& PackageName, UPackage* const Package, EAsyncLoadingResult::Type Result)
							{
								this->RetriedPackageCache.Add(PackagePathAsString, FMapPayload(PackageName, Package, Result));
							});

							const int32 RequestId = this->WrappedPackageLoader->LoadPackage(
								PackagePathClone,
								CustomPackageNameClone,
								CompletionDelegate,
								InPackageFlags,
								InPIEInstanceID,
								InPackagePriority,
								LinkerInstancingContextClone.Get(),
								InLoadFlags);
							this->WrappedPackageLoader->FlushLoading({ RequestId });

							// The completion delegate should have triggered so double check that now.
							FMapPayload* const Payload = this->RetriedPackageCache.Find(PackagePathAsString);
							if (ensure(Payload))
							{
								Payload->RequestId = RequestId;
								this->MaxFlushedRequestId = FMath::Max(this->MaxFlushedRequestId, RequestId);
							}
						});
					});

					ensure(Status == AutoRTFM::EContextStatus::AbortedByCascadingRetry);
				});

				return -1;
			}
			else
			{
				InCompletionDelegate.ExecuteIfBound(Payload->PackageName, Payload->LoadedPackage, Payload->Result);
				return Payload->RequestId;
			}
		}
		else
		{
			AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
			return WrappedPackageLoader->LoadPackage(PackagePath,
				CustomPackageName,
				InCompletionDelegate,
				InPackageFlags,
				InPIEInstanceID,
				InPackagePriority,
				InInstancingContext,
				InLoadFlags);
		}
	}

	int32 LoadPackage(const FPackagePath& PackagePath, FLoadPackageAsyncOptionalParams OptionalParams) override
	{
		if (AutoRTFM::IsClosed())
		{
			FLoadPackageAsyncDelegate CompletionDelegate;

			if (OptionalParams.CompletionDelegate.IsValid())
			{
				CompletionDelegate = *OptionalParams.CompletionDelegate.Get();
			}

			return LoadPackage(PackagePath,
				OptionalParams.CustomPackageName,
				CompletionDelegate,
				OptionalParams.PackageFlags,
				OptionalParams.PIEInstanceID,
				OptionalParams.PackagePriority,
				OptionalParams.InstancingContext,
				OptionalParams.LoadFlags);
		}
		else
		{
			AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
			return WrappedPackageLoader->LoadPackage(PackagePath, MoveTemp(OptionalParams));
		}
	}

	EAsyncPackageState::Type ProcessLoading(bool bUseTimeLimit, bool bUseFullTimeLimit, double TimeLimit) override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		return WrappedPackageLoader->ProcessLoading(bUseTimeLimit, bUseFullTimeLimit, TimeLimit);
	}
	
	EAsyncPackageState::Type ProcessLoadingUntilComplete(TFunctionRef<bool()> CompletionPredicate, double TimeLimit) override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		return WrappedPackageLoader->ProcessLoadingUntilComplete(CompletionPredicate, TimeLimit);
	}

	void CancelLoading() override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->CancelLoading();
	}

	void SuspendLoading() override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->SuspendLoading();
	}

	void ResumeLoading() override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->ResumeLoading();
	}

	void FlushLoading(TConstArrayView<int32> RequestIds) override
	{
		if (AutoRTFM::IsClosed())
		{
			AutoRTFM::Open([&]
			{
				for (const int32 RequestId : RequestIds)
				{
					if (RequestId > MaxFlushedRequestId)
					{
						TArray<int32> RequestIdsClone(RequestIds);
						
						const AutoRTFM::EContextStatus Status = AutoRTFM::Close([&]
						{
							AutoRTFM::CascadingRetryTransaction([this, RequestIdsClone]
							{
								UE_LOG(LogStreaming, Display, TEXT("A call to FlushLoading within a transaction is causing Verse to abort and retry."));
								WrappedPackageLoader->FlushLoading(RequestIdsClone);

								MaxFlushedRequestId = FMath::Max(MaxFlushedRequestId, FMath::Max(RequestIdsClone));
							});
						});

						ensure(Status == AutoRTFM::EContextStatus::AbortedByCascadingRetry);
					}
				}
			});
		}
		else
		{
			AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
			WrappedPackageLoader->FlushLoading(RequestIds);
		}
	}

	int32 GetNumQueuedPackages() override
	{
		return WrappedPackageLoader->GetNumQueuedPackages();
	}

	int32 GetNumAsyncPackages() override
	{
		return WrappedPackageLoader->GetNumAsyncPackages();
	}

	float GetAsyncLoadPercentage(const FName& PackageName) override
	{
		return WrappedPackageLoader->GetAsyncLoadPercentage(PackageName);
	}

	bool IsAsyncLoadingSuspended() override
	{
		return WrappedPackageLoader->IsAsyncLoadingSuspended();
	}

	bool IsInAsyncLoadThread() override
	{
		return WrappedPackageLoader->IsInAsyncLoadThread();
	}

	bool IsMultithreaded() override
	{
		return WrappedPackageLoader->IsMultithreaded();
	}

	bool IsAsyncLoadingPackages() override
	{
		return WrappedPackageLoader->IsAsyncLoadingPackages();
	}

	void NotifyConstructedDuringAsyncLoading(UObject* Object, bool bSubObject) override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->NotifyConstructedDuringAsyncLoading(Object, bSubObject);
	}

	void NotifyUnreachableObjects(const TArrayView<FUObjectItem*>& UnreachableObjects) override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->NotifyUnreachableObjects(UnreachableObjects);
	}

	void NotifyRegistrationEvent(const TCHAR* PackageName, const TCHAR* Name, ENotifyRegistrationType NotifyRegistrationType, ENotifyRegistrationPhase NotifyRegistrationPhase, UObject* (*InRegister)(), bool InbDynamic, UObject* FinishedObject) override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->NotifyRegistrationEvent(PackageName, Name, NotifyRegistrationType, NotifyRegistrationPhase, InRegister, InbDynamic, FinishedObject);
	}

	void NotifyRegistrationComplete() override
	{
		AutoRTFM::UnreachableIfTransactional(UnreachableMessage);
		WrappedPackageLoader->NotifyRegistrationComplete();
	}

	ELoaderType GetLoaderType() const override
	{
		return WrappedPackageLoader->GetLoaderType();
	}

private:
	static const TCHAR* const UnreachableMessage;
	IAsyncPackageLoader* const WrappedPackageLoader;

	struct FMapPayload final
	{
		FMapPayload(FName PackageName, UPackage* LoadedPackage, EAsyncLoadingResult::Type Result) :
			PackageName(PackageName), LoadedPackage(LoadedPackage), Result(Result) {}

		FName PackageName;
		UPackage* LoadedPackage;
		EAsyncLoadingResult::Type Result;
		int32 RequestId = -1;
	};

	TMap<FString, FMapPayload> RetriedPackageCache;
	int32 MaxFlushedRequestId = INT32_MIN;
};

const TCHAR* const FTransactionallySafeAsyncPackageLoader::UnreachableMessage = TEXT("Cannot call function within a transaction!");

IAsyncPackageLoader* MakeTransactionallySafeAsyncPackageLoader(IAsyncPackageLoader* const InWrappedPackageLoader)
{
	return new FTransactionallySafeAsyncPackageLoader(InWrappedPackageLoader);
}
