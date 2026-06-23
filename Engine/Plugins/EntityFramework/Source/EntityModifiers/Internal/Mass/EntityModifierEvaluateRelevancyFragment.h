// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterfaceInstance.h"
#include "Mass/EntityElementTypes.h"
#include "UObject/ObjectKey.h"
#include "EntityModifierBase.h"
#include "MassEntityTypes.h"
#include "EntityModifierEvaluateRelevancyFragment.generated.h"

#define UE_API ENTITYMODIFIERS_API

class UEntityModifierBase;

namespace verse
{
class modifier;
}

/** Fragment holding information about modifier's evaluation calls */
USTRUCT()
struct FEntityModifierEvaluateRelevancyFragment : public FMassFragment
{
	GENERATED_BODY()

	FEntityModifierEvaluateRelevancyFragment() = default;
	FEntityModifierEvaluateRelevancyFragment(TObjectPtr<UEntityModifierBase> InModifier)
		: Modifier(InModifier)
	{}

	UE_API void RecordEvaluateRelevancy(TNotNull<IEntityModifierEvaluateRelevancySource*> InSource);

	struct FSourceTracker
	{
		uint32 Generation = MAX_uint32;
		bool bRelevantWith = false;
	};

	// Map of source object -> last evaluate time, grown only. Assumes that modifiers will only be used by a few sources.
	TMap<TObjectKey<UObject>, FSourceTracker> Sources;
	TWeakObjectPtr<UEntityModifierBase> Modifier;
};

template<>
struct TMassFragmentTraits<FEntityModifierEvaluateRelevancyFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

#undef UE_API