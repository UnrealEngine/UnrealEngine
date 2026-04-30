// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/EngineTypes.h"
#include "RHIFeatureLevel.h"
#include "SceneTypes.h"
#include "Materials/MaterialIRCommon.h"
#include "Materials/MaterialTranslatorProfile.h"

#if WITH_EDITOR

struct FMaterialIRModuleBuilder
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

	bool Build(FMaterialIRModule* TargetModule);
};

#endif
