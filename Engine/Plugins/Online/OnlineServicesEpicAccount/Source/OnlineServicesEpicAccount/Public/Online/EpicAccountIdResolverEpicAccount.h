// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/EpicAccountIdResolver.h"
#include "Online/OnlineComponent.h"

namespace UE::Online {

class FEpicAccountIdResolverEpicAccount : public TOnlineComponent<IEpicAccountIdResolver>
{
public:
	FEpicAccountIdResolverEpicAccount(class FOnlineServicesEpicAccount& InServices);

	// Begin IEpicAccountIdResolver
	virtual TFuture<FAccountId> ResolveAccountId(const FAccountId LocalAccountId, const EOS_EpicAccountId EpicAccountId) override;
	virtual TFuture<TArray<FAccountId>> ResolveAccountIds(const FAccountId LocalAccountId, const TArray<EOS_EpicAccountId>& EpicAccountIds) override;
	// End IEpicAccountIdResolver
};

/* UE::Online */ }
