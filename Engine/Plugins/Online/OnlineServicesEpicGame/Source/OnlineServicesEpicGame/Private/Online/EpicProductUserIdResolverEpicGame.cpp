// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/EpicProductUserIdResolverEpicGame.h"

#include "Online/OnlineIdEpicGame.h"
#include "Online/OnlineServicesEpicGame.h"

namespace UE::Online {

FEpicProductUserIdResolverEpicGame::FEpicProductUserIdResolverEpicGame(FOnlineServicesEpicGame& InServices)
: TOnlineComponent(TEXT("EpicProductUserIdResolver"), InServices)
{
}

TFuture<FAccountId> FEpicProductUserIdResolverEpicGame::ResolveAccountId(const FAccountId LocalAccountId, const EOS_ProductUserId ProductUserId)
{
	const FAccountId AccountId = FOnlineAccountIdRegistryEpicGame::GetRegistered().FindOrAddAccountId(ProductUserId);
	
	return MakeFulfilledPromise<FAccountId>(AccountId).GetFuture();
}

TFuture<TArray<FAccountId>> FEpicProductUserIdResolverEpicGame::ResolveAccountIds(const FAccountId LocalAccountId, const TArray<EOS_ProductUserId>& ProductUserIds)
{
	FOnlineAccountIdRegistryEpicGame& Registry = FOnlineAccountIdRegistryEpicGame::GetRegistered();
	TArray<FAccountId> Result;
	Algo::Transform(ProductUserIds, Result, [&Registry](EOS_ProductUserId Elem) { return Registry.FindOrAddAccountId(Elem); });
	return MakeFulfilledPromise<TArray<FAccountId>>(MoveTemp(Result)).GetFuture();
}

/* UE::Online */ }
