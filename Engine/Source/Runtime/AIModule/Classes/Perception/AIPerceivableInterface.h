// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Interface.h"
#include "AIPerceivableInterface.generated.h"

struct FGenericTeamId;

UINTERFACE(MinimalAPI, BlueprintType)
class UAIPerceivableInterface : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

/**
 * Target-side placement information for a perceivable, read through FPerceptionTarget.
 * Separate from a sense's own reachability test (e.g. sight's IAISightTargetInterface::CanBeSeenFrom).
 */
class IAIPerceivableInterface
{
	GENERATED_IINTERFACE_BODY()

	/** World-space location a sense resolves this target to. */
	virtual FVector GetPerceptionLocation() const = 0;

	/** Team this perceivable belongs to, for the affiliation filter. */
	virtual FGenericTeamId GetPerceptionTeamId() const = 0;
};
