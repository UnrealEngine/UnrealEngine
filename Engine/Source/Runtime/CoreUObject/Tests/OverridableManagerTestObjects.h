// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Fixtures for OverridableManagerTest.cpp. Guarded by WITH_TESTS only (NOT && WITH_EDITOR): UHT emits their
// reflection (.gen.cpp) unconditionally, so an editor-disabled tests target (e.g. FoundationTests) would
// compile the gen code against stripped class declarations.
#if WITH_TESTS

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "OverridableManagerTestObjects.generated.h"

/**
 * Overridable containers behind a struct, the shape a details-panel paste of the struct notifies through.
 * Driven by change notifications only and never instanced from a template, so ForcePostConstructLink is not needed here.
 */
USTRUCT()
struct FOverridableManagerTestContainers
{
	GENERATED_BODY()

	UPROPERTY(Instanced, ExperimentalOverridableLogic)
	TArray<TObjectPtr<UObject>> DeltaSubArray;

	UPROPERTY(Instanced, ExperimentalOverridableLogic)
	TMap<int32, TObjectPtr<UObject>> DeltaSubMap;
};

UCLASS(meta=(UsesOverridableSerialization=true))
class UOverridableManagerTestSubObject : public UObject
{
	GENERATED_BODY()
};

UCLASS(meta=(UsesOverridableSerialization=true))
class UOverridableManagerTestObject : public UObject
{
	GENERATED_BODY()

public:
	/** Non-instanced reference, not owned by this object. */
	UPROPERTY()
	TObjectPtr<UObject> ExternalRef;

	/**
	 * Mirrors verse::entity::Components. ExperimentalOverridableLogic is what makes the manager record
	 * per-element Add/Remove sub-nodes; without it any edit degrades to a whole-array Replace.
	 *
	 * ForcePostConstructLink is required, not decorative: without it sub-object template instancing never
	 * runs, so an instance created from a template copies the template's element pointer and GetArchetype()
	 * stays the CDO.
	 */
	UPROPERTY(Instanced, ExperimentalOverridableLogic, ForcePostConstructLink)
	TArray<TObjectPtr<UObject>> DeltaSubArray;

	/** Map counterpart to DeltaSubArray, and the only way to reach a Modified map. */
	UPROPERTY(Instanced, ExperimentalOverridableLogic, ForcePostConstructLink)
	TMap<int32, TObjectPtr<UObject>> DeltaSubMap;

	/** Overridable containers one struct level down, for notifications that fan out from the struct. */
	UPROPERTY()
	FOverridableManagerTestContainers DeltaContainersInStruct;
};

#endif // WITH_TESTS
