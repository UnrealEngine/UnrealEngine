// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityTypes.h"
#include "MassNetRepresentationFragments.generated.h"

/**
 * Tag marking an entity on a client as having net-replicated representation.
 * Used by UMassNetRepresentationActorManagement to identify entities whose actors
 * are managed by replication, not local spawning.
 *
 * Moved out of the MassIrisReplication core (was FMassNetClientReplicatedTag in
 * MassNetFragments.h) because every consumer is part of the actor-rep companion plugin.
 */
USTRUCT()
struct FMassNetClientReplicatedTag : public FMassTag
{
	GENERATED_BODY()
};
