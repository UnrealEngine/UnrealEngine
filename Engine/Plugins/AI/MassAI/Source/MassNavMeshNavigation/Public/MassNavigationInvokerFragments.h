// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavAgentSelector.h"
#include "AI/Navigation/NavigationInvokerPriority.h"
#include "Mass/EntityElementTypes.h"
#include "MassNavigationInvokerFragments.generated.h"

/** Experimental. Invoker settings shared by every entity of a template whose UMassNavigationUserTrait requests navigation generation.
 *  Mirrors UNavigationInvokerComponent. */
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Mass navigation invokers are experimental.") FMassNavigationInvokerParameters : public FMassConstSharedFragment
{
	GENERATED_BODY()

	/** Navigation data is requested within a GenerationRadius circle around the entity. */
	UPROPERTY(EditAnywhere, Category = "Navigation Invoker"
		, meta = (ClampMin = "0.1", ClampMax = "6400000", UIMin = "0.1", UIMax = "6400000", ForceUnits = "cm"))
	float GenerationRadius = 3000.f;

	/** Navigation data can be discarded when outside of a RemovalRadius circle around the entity.
	 *  This is computed for all navigation invokers, so navigation data must be outside every invoker's RemovalRadius circle to be discarded. */
	UPROPERTY(EditAnywhere, Category = "Navigation Invoker"
		, meta = (ClampMin = "0.1", ClampMax = "6400000", UIMin = "0.1", UIMax = "6400000", ForceUnits = "cm"))
	float RemovalRadius = 5000.f;

	/** Restricts navigation generation to specific agents. */
	UPROPERTY(EditAnywhere, Category = "Navigation Invoker")
	FNavAgentSelector SupportedAgents;

	/** Experimental invocation priority. It will modify the order in which invoked tiles are being built
	 *  if SortPendingTilesMethod is set to SortByPriority. */
	UPROPERTY(EditAnywhere, Category = "Navigation Invoker")
	ENavigationInvokerPriority Priority = ENavigationInvokerPriority::Default;
};
