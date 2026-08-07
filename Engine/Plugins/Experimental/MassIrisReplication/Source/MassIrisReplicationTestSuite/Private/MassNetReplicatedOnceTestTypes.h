// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/ArchetypeCompositionTypes.h"
#include "MassNetReplicatedOnceTestTypes.generated.h"

/**
 * Test fragments for the ReplicatedOnce partition. Local to the MassIrisReplication test suite so
 * the shared MassEntityTestSuite types stay untouched.
 *
 * Classification is now driven by an injected FMassNetReplicationExclusions (the INI-backed
 * classifier), not a property flag - tests hand-build the exclusions and pass them to ScanFragment.
 * The fields are plain UPROPERTY() so the bucket is decided purely by the injected exclusions.
 */

/** Two per-frame POD fields by default; tests route 'Cosmetic' to initial-only via exclusions. */
USTRUCT()
struct FReplicatedOnceTestFragment_Mixed : public FMassFragment
{
	GENERATED_BODY()

	/** Per-frame: shipped every change in the state slot. */
	UPROPERTY()
	int32 PerFrame = 0;

	/** Routed to initial-only (creation header) when listed in the ReplicateOnce exclusions. */
	UPROPERTY()
	int32 Cosmetic = 0;
};

/** The same two field types, but the second is NOT config - the baseline for the SchemaId
 *  sensitivity test (moving a field config<->non-config must change the SchemaId). */
USTRUCT()
struct FReplicatedOnceTestFragment_BothPerFrame : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	int32 PerFrame = 0;

	UPROPERTY()
	int32 Cosmetic = 0;
};

/** A single POD field - exercises the initial-only-only admission path (bHasPayload gate) when the
 *  field is routed to ReplicateOnce via the injected exclusions. */
USTRUCT()
struct FReplicatedOnceTestFragment_ConfigOnly : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Cosmetic = 0;
};
