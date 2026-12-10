// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"
#include "Misc/NotNull.h"
#include "NavigationSystemTypes.h"
#include "MassNavigationInvokerProcessor.generated.h"

#define UE_API MASSNAVMESHNAVIGATION_API

/** Experimental. Hands the navigation system one invoker per entity that carries FMassNavigationInvokerParameters, placed at the entity's
 *  current location.
 *  Records are not merged, so the navigation system's active-tile update cost grows with the entity count. */
UCLASS(MinimalAPI, Experimental)
class UE_EXPERIMENTAL(6.0, "Mass navigation invokers are experimental.") UMassNavigationInvokerProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassNavigationInvokerProcessor();

protected:
	UE_API virtual EProcessorExecutionFlags GetExecutionFlagsInternal(TNotNull<const UObject*> Owner) const override;
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;

	/** Frame buffer, reset every Execute. */
	TArray<FNavigationInvokerRaw> Invokers;
};

#undef UE_API
