// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Factory/AnimNextFactoryParams.h"
#include "TraitCore/TraitBinding.h"
#include "TraitCore/TraitSharedData.h"

#include "LayerAssetDataTraitData.generated.h"


/** A trait that creates a anim graph at runtime based on asset and factory params of the layering setup and pushes it onto a blend stack*/
USTRUCT(meta = (DisplayName = "Layer Data Provider", ShowTooltip=true, Hidden))
struct FUAFLayerAssetDataTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = "Layer|Content", meta = (GetAllowedClasses = "/Script/UAFAnimGraph.AnimNextAnimGraphSettings:GetAllowedAssetClasses"))
	TObjectPtr<UObject> Asset = nullptr;

	UPROPERTY(EditAnywhere, Category = "Layer|Content", meta=(FactorySourceProperty = "Asset"))
	FAnimNextFactoryParams Parameters;
	
	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(Asset) \
	GeneratorMacro(Parameters)

	GENERATE_TRAIT_LATENT_PROPERTIES(FUAFLayerAssetDataTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
	
};
