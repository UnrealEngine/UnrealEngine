// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassSettings.h"
#include "MassLODTypes.h"
#include "MassBehaviorSettings.generated.h"

#define UE_API MASSAIBEHAVIOR_API

class UMassStateTreeProcessor;

UCLASS(MinimalAPI, config = Mass, defaultconfig, meta = (DisplayName = "Mass Behavior"))
class UMassBehaviorSettings : public UMassModuleSettings
{
	GENERATED_BODY()

public:
	UE_API UMassBehaviorSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	
	UPROPERTY(EditAnywhere, Category = "Mass|LOD", config)
	int32 MaxActivationsPerLOD[EMassLOD::Max];

	/**
	 * Class to use when creating dynamic processors to handle given StateTree assets.
	 * Can be also set via DefaultMass.ini file. 
	 */
	UPROPERTY(Config, EditAnywhere, Category="Mass|StateTree", NoClear)
	TSoftClassPtr<UMassStateTreeProcessor> DynamicStateTreeProcessorClass;

	/**
	 * 2D distance from the start of a nav link at which an agent following a navmesh path has reached it and starts using the link, unless
	 * its task overrides it. The default matches UAISystem::PathfollowingNavLinkAcceptanceRadius's unconfigured value, which
	 * UPathFollowingComponent uses.
	 */
	UPROPERTY(Config, EditAnywhere, Category="Mass|Navigation", meta = (ClampMin = "0.0", ForceUnits = "cm"))
	float NavLinkAcceptanceRadius = 0.f;
};

#undef UE_API
