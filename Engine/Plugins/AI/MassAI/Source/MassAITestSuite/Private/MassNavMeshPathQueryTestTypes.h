// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavFilters/NavigationQueryFilter.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "MassNavMeshPathQueryTestTypes.generated.h"

/** Query filter for tests, which nav data cache. */
UCLASS()
class UMassPathQueryTestFilter : public UNavigationQueryFilter
{
	GENERATED_BODY()
};

/** Query filter for tests, made for each querier, which records the querier it was last made for. */
UCLASS()
class UMassPathQueryTestQuerierFilter : public UNavigationQueryFilter
{
	GENERATED_BODY()

public:
	UMassPathQueryTestQuerierFilter(const FObjectInitializer& ObjectInitializer);

	mutable TWeakObjectPtr<const UObject> LastQuerier;

protected:
	virtual void InitializeFilter(const ANavigationData& NavData, const UObject* Querier, FNavigationQueryFilter& Filter) const override;
};
