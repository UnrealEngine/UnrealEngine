// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterfaceInstance.h"
#include "Mass/EntityElementTypes.h"
#include "UObject/ObjectKey.h"
#include "EntityModifierBase.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "EntityModifierRelevancyFragment.generated.h"

#define UE_API ENTITYMODIFIERS_API

class UEntityModifierBase;

namespace verse
{
class modifier;
}

/** Fragment holding information about modifier's relevancy to 'targets' (e.g. a mesh for animation) */
USTRUCT()
struct FEntityModifierRelevancyFragment : public FMassFragment
{
	GENERATED_BODY()

	FEntityModifierRelevancyFragment() = default;
	FEntityModifierRelevancyFragment(TObjectPtr<UEntityModifierBase> InModifier)
		: Modifier(InModifier)
	{}

	// Record the modifier with this fragment relevant to the specified target
	UE_API void RecordRelevancy(TNotNull<IEntityModifierRelevancyTarget*> InTarget);

	// Remove relevancy to the specified target
	UE_API void ClearRelevancy(TNotNull<IEntityModifierRelevancyTarget*> InTarget);

	// Check to see if the modifier with this fragment is relevant to any source
	UE_API bool IsRelevant() const;

	// Mark any targets as needing an update to their structure
	UE_API void BumpTargetsGeneration();

	struct FTargetTracker
	{
		uint32 Generation = MAX_uint32;
		bool bRelevantWith = false;
	};

	// Map of target object -> last evaluate generation. Assumes that modifiers will only be relevant to a few targets.
	TMap<TObjectKey<UObject>, FTargetTracker> Targets;
	TWeakObjectPtr<UEntityModifierBase> Modifier;
};

template<>
struct TMassFragmentTraits<FEntityModifierRelevancyFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

#undef UE_API