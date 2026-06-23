// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "Graph/AnimGraphReference.h"
#include "ModifierStack/LayerStackTrait.h"
#include "EntitySkeletonEasingModifierUAFFragment.generated.h"

/** Fragment used to write to UAF for easing_modifier(skeleton) */
USTRUCT()
struct FEntitySkeletonEasingModifierUAFFragment : public FMassFragment
{
	GENERATED_BODY()

	FEntitySkeletonEasingModifierUAFFragment() = default;
	explicit FEntitySkeletonEasingModifierUAFFragment(const UE::UAF::FAnimGraphReference& InGraphReference)
		: GraphReference(InGraphReference)
	{}

	UE::UAF::FAnimGraphReference GraphReference;
	FUAFLayerStackElement UAFLayerStackElement;
};

template<>
struct TMassFragmentTraits<FEntitySkeletonEasingModifierUAFFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};
