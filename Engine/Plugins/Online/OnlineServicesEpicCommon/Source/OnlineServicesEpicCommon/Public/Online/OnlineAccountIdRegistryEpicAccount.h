// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"
#include "Online/CoreOnline.h"

typedef struct EOS_EpicAccountIdDetails* EOS_EpicAccountId;

namespace UE::Online {

/**
 * Epic account id lookup implemented by the OnlineServicesEpicAccount account id registry.
 * It will be removed together with OnlineServicesEOS.
 */
class UE_DEPRECATED(6.0, "IOnlineAccountIdRegistryEpicAccount will be removed with OnlineServicesEOS. Use GetEpicAccountId / FindAccountId instead.") IOnlineAccountIdRegistryEpicAccount
	: public IOnlineAccountIdRegistry
{
public:
	virtual FAccountId GetAccountId(EOS_EpicAccountId EpicAccountId) = 0;
	virtual EOS_EpicAccountId GetEpicAccountId(const FAccountId& AccountId) const = 0;
};

} /* namespace UE::Online */
