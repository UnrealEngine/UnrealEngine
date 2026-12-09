// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/CoreOnline.h"
#include "Online/OnlineAccountIdRegistryEOSGS.h"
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
class FOnlineAccountIdRegistryEpicGame
	: public IOnlineAccountIdRegistryEOSGS
{
public:
	ONLINESERVICESEPICGAME_API FOnlineAccountIdRegistryEpicGame(EOnlineServices Services);

	virtual ~FOnlineAccountIdRegistryEpicGame() = default;

	// Begin IOnlineAccountIdRegistryEOSGS
	ONLINESERVICESEPICGAME_API virtual FAccountId FindOrAddAccountId(const EOS_ProductUserId ProductUserId) override;
	ONLINESERVICESEPICGAME_API virtual FAccountId FindAccountId(const EOS_ProductUserId ProductUserId) const override;
	ONLINESERVICESEPICGAME_API virtual EOS_ProductUserId GetProductUserId(const FAccountId& AccountId) const override;
	// End IOnlineAccountIdRegistryEOSGS

	// Begin IOnlineAccountIdRegistry
	ONLINESERVICESEPICGAME_API virtual FString ToString(const FAccountId& AccountId) const override;
	ONLINESERVICESEPICGAME_API virtual FString ToLogString(const FAccountId& AccountId) const override;
	ONLINESERVICESEPICGAME_API virtual TArray<uint8> ToReplicationData(const FAccountId& AccountId) const override;
	ONLINESERVICESEPICGAME_API virtual FAccountId FromReplicationData(const TArray<uint8>& ReplicationData) override;
	ONLINESERVICESEPICGAME_API virtual FAccountId FromStringData(const FString& StringData) override;
	// End IOnlineAccountIdRegistry

	/** The registry registered for EOnlineServices::EpicGame. */
	static ONLINESERVICESEPICGAME_API FOnlineAccountIdRegistryEpicGame& GetRegistered();
	/** The registry registered for Services, which must be EOnlineServices::Epic or EOnlineServices::EpicGame. */
	static ONLINESERVICESEPICGAME_API IOnlineAccountIdRegistryEOSGS& GetRegistered(EOnlineServices Services);

private:
	TOnlineBasicAccountIdRegistry<EOS_ProductUserId> Registry;
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FAccountId ONLINESERVICESEPICGAME_API CreateAccountId(const EOS_ProductUserId ProductUserId);

EOS_ProductUserId ONLINESERVICESEPICGAME_API GetProductUserId(const FAccountId& AccountId);
EOS_ProductUserId ONLINESERVICESEPICGAME_API GetProductUserIdChecked(const FAccountId& AccountId);

FAccountId ONLINESERVICESEPICGAME_API FindAccountId(EOnlineServices Services, const EOS_ProductUserId ProductUserId);

FAccountId ONLINESERVICESEPICGAME_API FindAccountIdChecked(EOnlineServices Services, const EOS_ProductUserId ProductUserId);

} /* namespace UE::Online */
