// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Factory/AnimNextFactoryParams.h"
#include "TraitCore/TraitBinding.h"
#include "TraitCore/TraitSharedData.h"

#include "LayerAssetDataTraitData.generated.h"


/** A trait that creates an UAF Graph at runtime based on the given asset in the layering setup and pushes it onto a blend stack*/
USTRUCT(meta = (DisplayName = "Layer Data Provider", ShowTooltip=true, Hidden))
struct FUAFLayerAssetDataTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = "Layer|Content", meta = (GetAllowedClasses = "/Script/UAFAnimGraph.AnimNextAnimGraphSettings:GetAllowedAssetClasses"))
	TObjectPtr<UObject> Asset = nullptr;
	
	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(Asset)

	GENERATE_TRAIT_LATENT_PROPERTIES(FUAFLayerAssetDataTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
	
};
