// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TraitCore/TraitBinding.h"
#include "TraitCore/TraitSharedData.h"
#include "Animation/MirrorDataTable.h"

#include "MirroringTraitData.generated.h"

/**
 * Mirroring Settings
 *
 * This struct holds all the information need to mirror keyframe data (i.e. Bones, Curves, Attributes)
 *
 * @see UMirrorDataTable, FMirroringTrait, FMirroringAdditiveTrait
 */
USTRUCT(BlueprintType, meta = (DisplayName = "Mirroring Trait Settings"))
struct FUAFMirroringTraitSettings
{
	GENERATED_BODY()

	// Whether to perform mirror pass
	UPROPERTY(EditAnywhere, Category = Settings, meta=(DisplayName = "Mirror"))
	bool bShouldMirror = true;

	// Whether to mirror bone transforms
	UPROPERTY(EditAnywhere, Category = Channels, meta=(DisplayName = "Bones", EditCondition="bShouldMirror", EditConditionHides))
	bool bShouldMirrorBones = true;

	// Whether to mirror animation curves
	UPROPERTY(EditAnywhere, Category = Channels, meta=(DisplayName = "Curves", EditCondition="bShouldMirror", EditConditionHides))
	bool bShouldMirrorCurves = true;

	// Whether to mirror attributes
	UPROPERTY(EditAnywhere, Category = Channels, meta=(DisplayName = "Attributes", EditCondition="bShouldMirror", EditConditionHides))
	bool bShouldMirrorAttributes = true;

	// Data table to map bones to their mirrored counterpart
	UPROPERTY(EditAnywhere, Category = Settings, meta = (ExportAsReference="true"))
	TObjectPtr<const UMirrorDataTable> MirrorDataTable = nullptr;

	// @todo: We need transitions settings (to properly handle DeadBlending).
};

/** A trait that can mirror an input's keyframe data. */
USTRUCT(meta = (DisplayName = "Mirroring", ShowTooltip = true))
struct FMirroringTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()
	
	UPROPERTY()
	FAnimNextTraitHandle Input;

	UPROPERTY(EditAnywhere, Category = "Settings", meta=(ShowOnlyInnerProperties))
	FUAFMirroringTraitSettings Settings;
	
	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(Input) \
	GeneratorMacro(Settings) \

	GENERATE_TRAIT_LATENT_PROPERTIES(FMirroringTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};

/** Same behaviour as FMirroringTrait, but as an additive (i.e. it only mirrors the super-trait’s output). */
USTRUCT(meta = (DisplayName = "Mirroring", ShowTooltip = true))
struct FMirroringAdditiveTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Settings", meta=(ShowOnlyInnerProperties))
	FUAFMirroringTraitSettings Settings;

	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(Settings) \

	GENERATE_TRAIT_LATENT_PROPERTIES(FMirroringAdditiveTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};

namespace UE::UAF
{
	// Namespaced alias
	using FMirroringTraitSettings = FUAFMirroringTraitSettings;
	using FMirroringTraitData = FMirroringTraitSharedData;
	using FMirroringAdditiveTraitData = FMirroringAdditiveTraitSharedData;
	
}