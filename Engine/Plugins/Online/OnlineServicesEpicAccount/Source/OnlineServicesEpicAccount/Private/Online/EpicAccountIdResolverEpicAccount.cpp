// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/EpicAccountIdResolverEpicAccount.h"

#include "Online/OnlineIdEpicAccount.h"
#include "Online/OnlineServicesEpicAccount.h"

namespace UE::Online {

FEpicAccountIdResolverEpicAccount::FEpicAccountIdResolverEpicAccount(FOnlineServicesEpicAccount& InServices)
: TOnlineComponent(TEXT("EpicAccountIdResolver"), InServices)
{
}

TFuture<FAccountId> FEpicAccountIdResolverEpicAccount::ResolveAccountId(const FAccountId LocalAccountId, const EOS_EpicAccountId EpicAccountId)
{
	const FAccountId AccountId = FOnlineAccountIdRegistryEpicAccount::GetRegistered().GetAccountId(EpicAccountId);
	
	return MakeFulfilledPromise<FAccountId>(AccountId).GetFuture();
}

TFuture<TArray<FAccountId>> FEpicAccountIdResolverEpicAccount::ResolveAccountIds(const FAccountId LocalAccountId, const TArray<EOS_EpicAccountId>& EpicAccountIds)
{
	FOnlineAccountIdRegistryEpicAccount& Registry = FOnlineAccountIdRegistryEpicAccount::GetRegistered();
	TArray<FAccountId> Result;
	Algo::Transform(EpicAccountIds, Result, [&Registry](EOS_EpicAccountId Elem) { return Registry.GetAccountId(Elem); });
	// Remove all invalid ids
	const bool bAnyInvalid = Result.Remove(FAccountId()) != 0;
	ensure(!bAnyInvalid);
	
	return MakeFulfilledPromise<TArray<FAccountId>>(MoveTemp(Result)).GetFuture();
}

/* UE::Online */ }
