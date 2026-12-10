// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassEntityTraitBase.h"
#include "MassNavigationInvokerFragments.h"
#include "MassNavigationUserTrait.generated.h"

#define UE_API MASSNAVMESHNAVIGATION_API

/** Experimental. Marks the entities of a template as users of the navigation system. With bRequestNavigation set, each entity requests
 *  navmesh generation around its location, as UNavigationInvokerComponent does for an actor; the template then needs another trait
 *  that adds FTransformFragment, and the navigation system must have GenerateNavigationOnlyAroundNavigationInvokers set. */
UCLASS(MinimalAPI, Experimental, meta = (DisplayName = "Navigation User"))
class UE_EXPERIMENTAL(6.0, "Mass navigation invokers are experimental.") UMassNavigationUserTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

protected:
	UE_API virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;

	/** Each entity of this template requests navmesh generation around its location. */
	UPROPERTY(Category = "Navigation User", EditAnywhere)
	bool bRequestNavigation = true;

	/** Radii, agents and priority of the generation request each entity makes. */
	UPROPERTY(Category = "Navigation User", EditAnywhere, meta = (EditCondition = "bRequestNavigation"))
	FMassNavigationInvokerParameters NavigationInvokerParameters;
};

#undef UE_API
