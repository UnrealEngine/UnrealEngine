// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/AdderRef.h"
#include "Modifiers/ActorModifierCoreSharedObject.h"
#include "UObject/ObjectKey.h"
#include "AvaMask2DModifierShared.generated.h"

class AActor;
class UAvaMask2DReadModifier;
class UGeometryMaskCanvas;

/** Represents a group of the modifiers in an actor */
USTRUCT()
struct FAvaMask2DReadModifierGroup
{
	GENERATED_BODY()

	/** All the modifiers found for an actor */
	UPROPERTY()
	TArray<TObjectPtr<UAvaMask2DReadModifier>> Modifiers;
};

/** Shared object for mask read modifiers to share data between each other */
UCLASS(Hidden, MinimalAPI)
class UAvaMask2DReadModifierShared : public UActorModifierCoreSharedObject
{
	GENERATED_BODY()

public:
	/** A maximum of four canvases can be gathered as only four mask indices are forwarded over (via an FLinearColor). */
	static constexpr int32 MaxCanvasGatherCount = 4;

	/** Adds the modifier to its actor group */
	void RegisterModifier(TNotNull<UAvaMask2DReadModifier*> InModifier);
	
	/** Removes the modifier from its actor group */
	void UnregisterModifier(TNotNull<UAvaMask2DReadModifier*> InModifier);

	/**
	 * Gathers all the canvases relevant to the modifier.
	 * If nesting is enabled, the first four canvases of modifiers found in the attach parent too.
	 * If nesting is disabled, only the modifier's own canvas will be gathered.
	 * @see MaxCanvasGatherCount
	 */
	int32 GatherCanvases(TNotNull<UAvaMask2DReadModifier*> InModifier, TAdderReserverRef<TNotNull<const UGeometryMaskCanvas*>> InCanvases) const;

	/** Adds the referenced objects in modifier groups */
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

private:
	/** Read modifiers grouped by actors */
	TMap<TObjectKey<AActor>, FAvaMask2DReadModifierGroup> ModifierGroups;
};
