// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoStoreOnDemand.h"
#include "HAL/PlatformTime.h"

#ifndef WITH_IOSTORE_ONDEMAND_TESTS
#define WITH_IOSTORE_ONDEMAND_TESTS 0
#endif

#define UE_API IOSTOREONDEMANDCORE_API

namespace UE::IoStore
{

///////////////////////////////////////////////////////////////////////////////
struct FOnDemandWeakContentHandle
{
	inline bool operator==(const FOnDemandWeakContentHandle& Other) const
	{
		return HandleId == Other.HandleId;
	}

	inline bool operator!=(const FOnDemandWeakContentHandle& Other) const
	{
		return HandleId != Other.HandleId;
	}

	inline friend uint32 GetTypeHash(const FOnDemandWeakContentHandle& Handle)
	{
		return GetTypeHash(Handle.HandleId);
	}

	UE_API static FOnDemandWeakContentHandle FromUnsafeHandle(UPTRINT HandleId);

	UPTRINT			HandleId = 0;
	FSharedString	DebugName;
};

///////////////////////////////////////////////////////////////////////////////
class FOnDemandInternalContentHandle
{
public:
	FOnDemandInternalContentHandle()
		: DebugName(TEXT("NoName"))
	{ }

	FOnDemandInternalContentHandle(FSharedString InDebugName)
		: DebugName(InDebugName)
	{ }

	UE_API ~FOnDemandInternalContentHandle();

	UPTRINT HandleId() const { return UPTRINT(this); }

	FSharedString			DebugName;
	FWeakOnDemandIoStore	IoStore;
};

////////////////////////////////////////////////////////////////////////////////
class FOnDemandInternalInstallRequest
{
public:
	using EStatus = FOnDemandRequest::EStatus;

	UE_API static uint32 NextSeqNo;

	static bool SortByPriority(FSharedInternalInstallRequest LHS, FSharedInternalInstallRequest RHS)
	{
		if (LHS->Args.Priority == RHS->Args.Priority)
		{
			return LHS->SeqNo > RHS->SeqNo;
		}
		return static_cast<uint8>(LHS->Args.Priority) < static_cast<uint8>(RHS->Args.Priority);
	};

	FOnDemandInternalInstallRequest(
		FOnDemandInstallArgs&& InArgs,
		FOnDemandInstallCompleted&& InOnCompleted,
		FOnDemandInstallProgressed&& InOnProgress)
			: Args(MoveTemp(InArgs))
			, OnCompleted(MoveTemp(InOnCompleted))
			, OnProgress(MoveTemp(InOnProgress))
	{ }

	bool IsCancelRequested() const { return EIoErrorCode::Cancelled == ErrorCode.load(std::memory_order_relaxed); }

	FOnDemandInstallArgs		Args;
	FOnDemandInstallCompleted	OnCompleted;
	FOnDemandInstallProgressed	OnProgress;
	uint32						SeqNo = NextSeqNo++;
	std::atomic<EStatus>		Status{EStatus::Pending};
	std::atomic<EIoErrorCode>	ErrorCode{EIoErrorCode::Unknown};
};

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
UE_API FString LexToString(const UE::IoStore::FOnDemandInternalContentHandle& Handle);
UE_API FString LexToString(const UE::IoStore::FOnDemandInternalInstallRequest& Request);


#undef UE_API
