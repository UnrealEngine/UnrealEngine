// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ArchetypeCompositionTypes.h"
#include "MassNetRepresentationFragments.generated.h"

/**
 * Tag marking an entity on a client as having net-replicated representation.
 * Used by UMassNetRepresentationActorManagement to identify entities whose actors
 * are managed by replication, not local spawning.
 */
USTRUCT()
struct FMassNetClientActorReplicatedTag : public FMassTag
{
	GENERATED_BODY()
};
