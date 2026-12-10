// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialInstanceBasePropertyOverrides.h"

#include "Containers/ArrayView.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialInstanceBasePropertyOverrides)

FMaterialInstanceBasePropertyOverrides::FMaterialInstanceBasePropertyOverrides()
	: bOverride_OpacityMaskClipValue(false)
	, bOverride_BlendMode(false)
	, bOverride_ShadingModel(false)
	, bOverride_TranslucencyLightingMode(false)
	, bOverride_DitheredLODTransition(false)
	, bOverride_CastDynamicShadowAsMasked(false)
	, bOverride_TwoSided(false)
	, bOverride_bIsThinSurface(false)
	, bOverride_OutputTranslucentVelocity(false)
	, bOverride_bHasPixelAnimation(false)
	, bOverride_bEnableTessellation(false)
	, bOverride_DisplacementScaling(false)
	, bOverride_bEnableDisplacementFade(false)
	, bOverride_DisplacementFadeRange(false)
	, bOverride_MaxWorldPositionOffsetDisplacement(false)
	, bOverride_CompatibleWithLumenCardSharing(false)
	, bOverride_UsageFlags(0)
	, TwoSided(0)
	, bIsThinSurface(false)
	, DitheredLODTransition(0)
	, bCastDynamicShadowAsMasked(false)
	, bOutputTranslucentVelocity(false)
	, bHasPixelAnimation(false)
	, bEnableTessellation(false)
	, bEnableDisplacementFade(false)
	, bCompatibleWithLumenCardSharing(false)
	, BlendMode(BLEND_Opaque)
	, ShadingModel(MSM_DefaultLit)
	, TranslucencyLightingMode(TLM_VolumetricNonDirectional)
	, OpacityMaskClipValue(.333333f)
	, DisplacementScaling()
	, DisplacementFadeRange()
	, MaxWorldPositionOffsetDisplacement(0.0f)
	, UsageFlags(0)
{
}

bool FMaterialInstanceBasePropertyOverrides::operator==(const FMaterialInstanceBasePropertyOverrides& Other) const
{
	return bOverride_OpacityMaskClipValue == Other.bOverride_OpacityMaskClipValue &&
		bOverride_BlendMode == Other.bOverride_BlendMode &&
		bOverride_ShadingModel == Other.bOverride_ShadingModel &&
		bOverride_TranslucencyLightingMode == Other.bOverride_TranslucencyLightingMode &&
		bOverride_DitheredLODTransition == Other.bOverride_DitheredLODTransition &&
		bOverride_CastDynamicShadowAsMasked == Other.bOverride_CastDynamicShadowAsMasked &&
		bOverride_TwoSided == Other.bOverride_TwoSided &&
		bOverride_bIsThinSurface == Other.bOverride_bIsThinSurface &&
		bOverride_OutputTranslucentVelocity == Other.bOverride_OutputTranslucentVelocity &&
		bOverride_bHasPixelAnimation == Other.bOverride_bHasPixelAnimation &&
		bOverride_bEnableTessellation == Other.bOverride_bEnableTessellation &&
		bOverride_DisplacementScaling == Other.bOverride_DisplacementScaling &&
		bOverride_bEnableDisplacementFade == Other.bOverride_bEnableDisplacementFade &&
		bOverride_DisplacementFadeRange == Other.bOverride_DisplacementFadeRange &&
		bOverride_MaxWorldPositionOffsetDisplacement == Other.bOverride_MaxWorldPositionOffsetDisplacement &&
		bOverride_CompatibleWithLumenCardSharing == Other.bOverride_CompatibleWithLumenCardSharing &&
		bOverride_UsageFlags == Other.bOverride_UsageFlags &&
		OpacityMaskClipValue == Other.OpacityMaskClipValue &&
		BlendMode == Other.BlendMode &&
		TwoSided == Other.TwoSided &&
		ShadingModel == Other.ShadingModel &&
		TranslucencyLightingMode == Other.TranslucencyLightingMode &&
		bIsThinSurface == Other.bIsThinSurface &&
		DitheredLODTransition == Other.DitheredLODTransition &&
		bCastDynamicShadowAsMasked == Other.bCastDynamicShadowAsMasked &&
		bOutputTranslucentVelocity == Other.bOutputTranslucentVelocity &&
		bHasPixelAnimation == Other.bHasPixelAnimation &&
		bEnableTessellation == Other.bEnableTessellation &&
		DisplacementScaling == Other.DisplacementScaling &&
		bEnableDisplacementFade == Other.bEnableDisplacementFade &&
		DisplacementFadeRange == Other.DisplacementFadeRange &&
		bCompatibleWithLumenCardSharing == Other.bCompatibleWithLumenCardSharing &&
		MaxWorldPositionOffsetDisplacement == Other.MaxWorldPositionOffsetDisplacement &&
		UsageFlags == Other.UsageFlags;
}

bool FMaterialInstanceBasePropertyOverrides::operator!=(const FMaterialInstanceBasePropertyOverrides& Other) const
{
	return !(*this == Other);
}

bool FMaterialInstanceBasePropertyOverrides::IsPermutingOverride(FName InOverrideName)
{
	// These only change uniform values, every other override changes shader code
	static const FName NonPermutingOverrides[] =
	{
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_DisplacementScaling),
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_bEnableDisplacementFade),
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_DisplacementFadeRange),
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_MaxWorldPositionOffsetDisplacement),
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_CompatibleWithLumenCardSharing),
	};
	return !MakeArrayView(NonPermutingOverrides).Contains(InOverrideName);
}

void FMaterialInstanceBasePropertyOverrides::ClearPermutingOverrides()
{
	// Every override IsPermutingOverride accepts, the ones UMaterialInstance::HasOverridenBaseProperties compares
	bOverride_OpacityMaskClipValue = false;
	bOverride_BlendMode = false;
	bOverride_ShadingModel = false;
	bOverride_TranslucencyLightingMode = false;
	bOverride_DitheredLODTransition = false;
	bOverride_CastDynamicShadowAsMasked = false;
	bOverride_TwoSided = false;
	bOverride_bIsThinSurface = false;
	bOverride_OutputTranslucentVelocity = false;
	bOverride_bHasPixelAnimation = false;
	bOverride_bEnableTessellation = false;
	bOverride_UsageFlags = 0;
}

void FMaterialInstanceBasePropertyOverrides::CopyPermutingOverrides(FMaterialInstanceBasePropertyOverrides const& InOther)
{
	// The overrides ClearPermutingOverrides clears, with their values
	bOverride_OpacityMaskClipValue = InOther.bOverride_OpacityMaskClipValue;
	OpacityMaskClipValue = InOther.OpacityMaskClipValue;
	bOverride_BlendMode = InOther.bOverride_BlendMode;
	BlendMode = InOther.BlendMode;
	bOverride_ShadingModel = InOther.bOverride_ShadingModel;
	ShadingModel = InOther.ShadingModel;
	bOverride_TranslucencyLightingMode = InOther.bOverride_TranslucencyLightingMode;
	TranslucencyLightingMode = InOther.TranslucencyLightingMode;
	bOverride_DitheredLODTransition = InOther.bOverride_DitheredLODTransition;
	DitheredLODTransition = InOther.DitheredLODTransition;
	bOverride_CastDynamicShadowAsMasked = InOther.bOverride_CastDynamicShadowAsMasked;
	bCastDynamicShadowAsMasked = InOther.bCastDynamicShadowAsMasked;
	bOverride_TwoSided = InOther.bOverride_TwoSided;
	TwoSided = InOther.TwoSided;
	bOverride_bIsThinSurface = InOther.bOverride_bIsThinSurface;
	bIsThinSurface = InOther.bIsThinSurface;
	bOverride_OutputTranslucentVelocity = InOther.bOverride_OutputTranslucentVelocity;
	bOutputTranslucentVelocity = InOther.bOutputTranslucentVelocity;
	bOverride_bHasPixelAnimation = InOther.bOverride_bHasPixelAnimation;
	bHasPixelAnimation = InOther.bHasPixelAnimation;
	bOverride_bEnableTessellation = InOther.bOverride_bEnableTessellation;
	bEnableTessellation = InOther.bEnableTessellation;
	bOverride_UsageFlags = InOther.bOverride_UsageFlags;
	UsageFlags = InOther.UsageFlags;
}

bool FMaterialInstanceBasePropertyOverrides::HasPermutingOverrides() const
{
	FMaterialInstanceBasePropertyOverrides Cleared = *this;
	Cleared.ClearPermutingOverrides();
	return Cleared != *this;
}
