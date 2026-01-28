// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TraitCore/Trait.h"
#include "TraitCore/TraitBinding.h"

#include "ApplyAdditivePerBoneTraitData.generated.h"

class UHierarchyTable;

namespace UE::UAF
{

// A trait that can apply a mesh or local space additive with an additional mask.
USTRUCT(meta = (DisplayName = "Apply Additive Per Bone", ShowTooltip=true))
struct FApplyAdditivePerBoneTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	// Base to apply additive to.
	UPROPERTY()
	FAnimNextTraitHandle Base;

	// Additive to apply.
	UPROPERTY()
	FAnimNextTraitHandle Additive;
	
	// TODO: To be changed over to UStandaloneBlendProfile
	// HierarchyTable Mask asset
	UPROPERTY(EditAnywhere, Category = "Default")
	TObjectPtr<UHierarchyTable> BlendProfile = nullptr;
	
	// How much to apply of the additive 
	UPROPERTY(EditAnywhere, Category = "Default")
	float Alpha = 1.0f;
	
	// Whether to apply in mesh or local space
	UPROPERTY(EditAnywhere, Category = "Default")
	bool bMeshSpaceBlend = false;

	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(Alpha) \
	GeneratorMacro(BlendProfile) \
	GeneratorMacro(bMeshSpaceBlend) \

	GENERATE_TRAIT_LATENT_PROPERTIES(FApplyAdditivePerBoneTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};
}
