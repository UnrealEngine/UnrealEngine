// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/OnlineIdEpicGame.h"

namespace UE::Online {

FAccountId CreateAccountId(const EOS_ProductUserId ProductUserId)
{
	return FOnlineAccountIdRegistryEpicGame::GetRegistered().FindOrAddAccountId(ProductUserId);
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
EOS_ProductUserId GetProductUserId(const FAccountId& AccountId)
{
	return FOnlineAccountIdRegistryEpicGame::GetRegistered(AccountId.GetOnlineServicesType()).GetProductUserId(AccountId);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

EOS_ProductUserId GetProductUserIdChecked(const FAccountId& AccountId)
{
	EOS_ProductUserId ProductUserId = GetProductUserId(AccountId);
	check(EOS_ProductUserId_IsValid(ProductUserId) == EOS_TRUE);
	return ProductUserId;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FAccountId FindAccountId(EOnlineServices Services, const EOS_ProductUserId ProductUserId)
{
	return FOnlineAccountIdRegistryEpicGame::GetRegistered(Services).FindAccountId(ProductUserId);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FAccountId FindAccountIdChecked(EOnlineServices Services, const EOS_ProductUserId ProductUserId)
{
	FAccountId Result = FindAccountId(Services, ProductUserId);
	check(Result.IsValid());
	return Result;
}

/* UE::Online */ }