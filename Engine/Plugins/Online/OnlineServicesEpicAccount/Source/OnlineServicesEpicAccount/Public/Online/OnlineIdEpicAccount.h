// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/CoreOnline.h"
#include "Online/OnlineAccountIdRegistryEpicAccount.h"
#include "Online/OnlineIdCommon.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_common.h"

namespace UE::Online {

PRAGMA_DISABLE_DEPRECATION_WARNINGS
/**
 * Account id registry specifically for EOS id's which are segmented.
 */
class FOnlineAccountIdRegistryEpicAccount
	: public IOnlineAccountIdRegistryEpicAccount
{
public:
	virtual ~FOnlineAccountIdRegistryEpicAccount() = default;

	// Begin IOnlineAccountIdRegistryEpicAccount
	virtual FAccountId GetAccountId(const EOS_EpicAccountId EpicAccountId) override;
	virtual EOS_EpicAccountId GetEpicAccountId(const FAccountId& AccountId) const override;
	// End IOnlineAccountIdRegistryEpicAccount

	// Begin IOnlineAccountIdRegistry
	virtual FString ToString(const FAccountId& AccountId) const override;
	virtual FString ToLogString(const FAccountId& AccountId) const override;
	virtual TArray<uint8> ToReplicationData(const FAccountId& AccountId) const override;
	virtual FAccountId FromReplicationData(const TArray<uint8>& ReplicationData) override;
	virtual FAccountId FromStringData(const FString& StringData) override;
	// End IOnlineAccountIdRegistry

	static FOnlineAccountIdRegistryEpicAccount& GetRegistered();

private:
	friend class FOnlineServicesEpicAccountModule;

	FOnlineAccountIdRegistryEpicAccount();

	TOnlineBasicAccountIdRegistry<EOS_EpicAccountId> Registry;
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FAccountId ONLINESERVICESEPICACCOUNT_API CreateAccountId(const EOS_EpicAccountId EpicAccountId);

EOS_EpicAccountId ONLINESERVICESEPICACCOUNT_API GetEpicAccountId(const FAccountId& AccountId);
EOS_EpicAccountId ONLINESERVICESEPICACCOUNT_API GetEpicAccountIdChecked(const FAccountId& AccountId);

FAccountId ONLINESERVICESEPICACCOUNT_API FindAccountId(EOnlineServices Services, const EOS_EpicAccountId EpicAccountId);

FAccountId ONLINESERVICESEPICACCOUNT_API FindAccountIdChecked(EOnlineServices Services, const EOS_EpicAccountId EpicAccountId);

} /* namespace UE::Online */
