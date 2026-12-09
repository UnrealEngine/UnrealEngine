// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/TransactionallySafeRWLock.h"
#include "Online/OnlineAccountIdRegistryEOSGS.h"
#include "Online/OnlineIdEpicAccount.h"

class FAccountIdReplicationTest;

namespace UE::Online {

class FOnlineAccountIdDataEOS
{
public:
	EOS_EpicAccountId EpicAccountId = nullptr;
	EOS_ProductUserId ProductUserId = nullptr;
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS
/**
 * Account id registry specifically for EOS id's which are an EOS_EpicAccountId/EOS_ProductUserId pair.
 * Used by OnlineServicesEOS. It lives here so the Epic account id free functions can reach EOS account ids,
 * and is deleted together with OnlineServicesEOS.
 */
class FOnlineAccountIdRegistryEOS : public IOnlineAccountIdRegistryEOSGS
{
public:
	virtual ~FOnlineAccountIdRegistryEOS() = default;

	// Begin IOnlineAccountIdRegistry
	ONLINESERVICESEPICACCOUNT_API virtual FString ToString(const FAccountId& AccountId) const override;
	ONLINESERVICESEPICACCOUNT_API virtual FString ToLogString(const FAccountId& AccountId) const override;
	ONLINESERVICESEPICACCOUNT_API virtual TArray<uint8> ToReplicationData(const FAccountId& AccountId) const override;
	ONLINESERVICESEPICACCOUNT_API virtual FAccountId FromReplicationData(const TArray<uint8>& ReplicationString) override;
	ONLINESERVICESEPICACCOUNT_API virtual FAccountId FromStringData(const FString& StringData) override;
	// End IOnlineAccountIdRegistry

	// Begin IOnlineAccountRegistryEOSGS
	ONLINESERVICESEPICACCOUNT_API virtual FAccountId FindOrAddAccountId(const EOS_ProductUserId ProductUserId) override;
	ONLINESERVICESEPICACCOUNT_API virtual FAccountId FindAccountId(const EOS_ProductUserId ProductUserId) const override;
	ONLINESERVICESEPICACCOUNT_API virtual EOS_ProductUserId GetProductUserId(const FAccountId& AccountId) const override;
	// End IOnlineAccountRegistryEOSGS

	ONLINESERVICESEPICACCOUNT_API FAccountId FindAccountId(const EOS_EpicAccountId EpicAccountId) const;
	ONLINESERVICESEPICACCOUNT_API FAccountId FindOrAddAccountId(const EOS_EpicAccountId EpicAccountId, const EOS_ProductUserId ProductUserId);

	// Return copies as it is not thread safe to return pointers/references to array elements, in case the array is grown+relocated on another thread.
	ONLINESERVICESEPICACCOUNT_API FOnlineAccountIdDataEOS GetAccountIdData(const FAccountId& AccountId) const;

	static ONLINESERVICESEPICACCOUNT_API FOnlineAccountIdRegistryEOS& Get();

	template<typename IdType>
	static inline bool ValidateOnlineId(const TOnlineId<IdType> OnlineId)
	{
		return OnlineId.IsValid() && (OnlineId.GetOnlineServicesType() == EOnlineServices::Epic);
	}

private:
	friend class FAuthEOS;
	friend class FOnlineServicesEOSModule;
	friend FAccountIdReplicationTest;

	mutable FTransactionallySafeRWLock Lock;

	TArray<FOnlineAccountIdDataEOS> AccountIdData; // Actual container for the info, indexed by the handle

	TMap<EOS_EpicAccountId, FAccountId> EpicAccountIdToAccountId; // Map of EOS_EpicAccountId to the associated handle.
	TMap<EOS_ProductUserId, FAccountId> ProductUserIdToAccountId; // Map of EOS_ProductUserId to the associated handle.
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS

} /* namespace UE::Online */
