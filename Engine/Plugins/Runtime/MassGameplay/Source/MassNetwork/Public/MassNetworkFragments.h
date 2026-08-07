// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassCommonTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "MassNetworkFragments.generated.h"

/**
 * Per-entity FMassNetworkID storage; the canonical NetID slot for an entity.
 */
USTRUCT()
struct FMassNetworkIDFragment : public FMassFragment
{
	GENERATED_BODY()

	FMassNetworkID NetID;
};
