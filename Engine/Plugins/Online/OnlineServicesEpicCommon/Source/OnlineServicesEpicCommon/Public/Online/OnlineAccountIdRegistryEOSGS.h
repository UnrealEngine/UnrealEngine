// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"
#include "Online/CoreOnline.h"
#include "Online/OnlineIdCommon.h"

typedef struct EOS_ProductUserIdDetails* EOS_ProductUserId;

namespace UE::Online {

/**
 * Product user id lookup shared by the OnlineServicesEOSGS, OnlineServicesEOS and OnlineServicesEpicGame account id registries,
 * so the product user id resolvers and free functions work for both Epic and EpicGame account ids.
 * It will be removed together with OnlineServicesEOS and OnlineServicesEOSGS.
 */
class UE_DEPRECATED(6.0, "IOnlineAccountIdRegistryEOSGS will be removed with OnlineServicesEOSGS. Use GetProductUserId / FindAccountId instead.") IOnlineAccountIdRegistryEOSGS
	: public IOnlineAccountIdRegistry
{
public:
	virtual FAccountId FindOrAddAccountId(const EOS_ProductUserId ProductUserId) = 0;
	virtual FAccountId FindAccountId(EOS_ProductUserId ProductUserId) const = 0;
	virtual EOS_ProductUserId GetProductUserId(const FAccountId& AccountId) const = 0;
};

} /* namespace UE::Online */
