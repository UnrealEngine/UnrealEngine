// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/EngineTypes.h"
#include "RHIFeatureLevel.h"
#include "SceneTypes.h"
#include "Materials/MaterialIRCommon.h"
#include "Materials/MaterialIRUserData.h"
#include "Materials/MaterialTranslatorProfile.h"

#if WITH_EDITOR

struct FMaterialIRModuleBuildParams
{
	UMaterialInterface* MaterialInterface{};
	EShaderPlatform ShaderPlatform = EShaderPlatform::SP_NumPlatforms;
	const ITargetPlatform* TargetPlatform{};
	ERHIFeatureLevel::Type FeatureLevel = ERHIFeatureLevel::Num;
	EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num;
	EBlendMode BlendMode = EBlendMode::BLEND_MAX;
	const FStaticParameterSet* StaticParameters{};
	FMaterialInsights* TargetInsights{};
	UMaterialExpression* PreviewExpression{};
	EMaterialTranslatorProfile Profile = EMaterialTranslatorProfile::Compatibility;
	bool bIsPreviewMaterial = false;
};

struct FMaterialIRModuleBuilder
{
	UE_NONCOPYABLE(FMaterialIRModuleBuilder);

	FMaterialIRModuleBuilder(const FMaterialIRModuleBuildParams& Params);
	~FMaterialIRModuleBuilder();
	
	// Build-scoped sidecar data accessible to expression Build() implementations during translation.
	FMaterialIRUserData& UserData();

	// @massimo.tristano Decompose this function and expose each individual stage
	// so that we can move more some material specific logic still living in the
	// builder outside of MIR to the frontend (the translator driver, currently FMaterial::Translate_New).
	bool Build(FMaterialIRModule* TargetModule);

	/*--------------------------------- Internal ---------------------------------*/

	// Backing allocator for the builder implementation and any build-scoped sidecar data.
	FMemStackBase Allocator;

	// Pointer to the private builder state; allocated at construction time.
	MIR::Internal::FMaterialIRModuleBuilderImpl* Impl{};
};

#endif
