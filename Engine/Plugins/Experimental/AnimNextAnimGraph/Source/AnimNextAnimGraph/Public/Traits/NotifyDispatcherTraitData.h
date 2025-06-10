// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/Trait.h"
#include "TraitCore/TraitBinding.h"
#include "NotifyDispatcherTraitData.generated.h"

USTRUCT(meta = (DisplayName = "Notify Dispatcher"))
struct FAnimNextNotifyDispatcherTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro)

	GENERATE_TRAIT_LATENT_PROPERTIES(FAnimNextNotifyDispatcherTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};

namespace UE::AnimNext
{
	// Namespaced alias
	using FNotifyDispatcherData = FAnimNextNotifyDispatcherTraitSharedData;
}