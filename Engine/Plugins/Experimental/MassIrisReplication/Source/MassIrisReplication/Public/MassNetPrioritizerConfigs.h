// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Iris/ReplicationSystem/Prioritization/SphereNetObjectPrioritizer.h"
#include "Iris/ReplicationSystem/Prioritization/NetObjectCountLimiter.h"
#include "MassNetPrioritizerConfigs.generated.h"

/**
 * Per-profile UNetObjectPrioritizerConfig subclasses. Each NetObjectPrioritizerDefinitions
 * row in DefaultEngine.ini ([/Script/IrisCore.NetObjectPrioritizerDefinitions]) names a
 * ConfigClassName whose CDO supplies the runtime values to the prioritizer instance.
 *
 * Pointing every Mass-prefixed row at the engine-side base CDO (USphereNetObjectPrioritizerConfig,
 * UNetObjectCountLimiterConfig) makes them share one set of numbers and behave identically.
 * Each subclass below gets its own ini section ([/Script/MassIrisReplication.<Class>]) and
 * therefore its own values without any C++ override - only declaration is needed.
 *
 * All subclasses are intentionally empty. Tuning happens in ini.
 */

// The MassEntityProfile meta tag makes the editor helper
// UMassNetEditorHelpers::GetMassPrioritizerProfiles surface this class in the
// FMassNetReplicationConfig dropdown. Project-side prioritizer configs that opt in via
// the same meta tag show up too, regardless of class-name prefix.
UCLASS(transient, config=Engine, meta=(MassEntityProfile), MinimalAPI)
class UMassEntityDefaultPrioritizerConfig : public USphereNetObjectPrioritizerConfig
{
	GENERATED_BODY()
};

UCLASS(transient, config=Engine, meta=(MassEntityProfile), MinimalAPI)
class UMassEntityVIPPrioritizerConfig : public USphereNetObjectPrioritizerConfig
{
	GENERATED_BODY()
};

UCLASS(transient, config=Engine, meta=(MassEntityProfile), MinimalAPI)
class UMassEntityNoLimitPrioritizerConfig : public USphereNetObjectPrioritizerConfig
{
	GENERATED_BODY()
};

UCLASS(transient, config=Engine, meta=(MassEntityProfile), MinimalAPI)
class UMassEntityCountLimitedPrioritizerConfig : public UNetObjectCountLimiterConfig
{
	GENERATED_BODY()
};
