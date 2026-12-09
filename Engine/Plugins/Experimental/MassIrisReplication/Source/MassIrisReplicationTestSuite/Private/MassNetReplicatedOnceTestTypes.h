// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Templates/SubclassOf.h"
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

/** A hard object reference, collected into the proxy's reference array. */
USTRUCT()
struct FObjectRefTestFragment_Object : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> Object = nullptr;
};

/** A class reference with UObject as its MetaClass, which the client's PropertyClass check covers fully. */
USTRUCT()
struct FObjectRefTestFragment_PlainClass : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UClass> Class = nullptr;
};

/** A class reference with a typed MetaClass, which the client cannot validate and the scan excludes. */
USTRUCT()
struct FObjectRefTestFragment_TypedClass : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	TSubclassOf<AActor> ActorClass;
};

/** A hard reference and a typed class reference in one struct, so reference collection stops at the nested class. */
USTRUCT()
struct FObjectRefTestNestedTypedClassRefs
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> Object = nullptr;

	UPROPERTY()
	TSubclassOf<AActor> ActorClass;
};

USTRUCT()
struct FObjectRefTestFragment_NestedTypedClass : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY()
	FObjectRefTestNestedTypedClassRefs Refs;
};
