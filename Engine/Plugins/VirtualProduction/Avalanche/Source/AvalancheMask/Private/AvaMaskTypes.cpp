// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaMaskTypes.h"

#include "AvaMaskLog.h"
#include "AvaMaskUtilities.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

bool FAvaMask2DMaterialParameters::HasSameParameters(const FAvaMask2DMaterialParameters& InOther) const
{
	constexpr float Tolerance = UE_SMALL_NUMBER;

	return BlendMode == InOther.BlendMode
		&& Texture == InOther.Texture
		&& FMath::IsNearlyEqual(BaseOpacity, InOther.BaseOpacity, Tolerance)
		&& ChannelAsVector.Equals(InOther.ChannelAsVector, Tolerance)
		&& bInvert == InOther.bInvert
		&& Padding.Equals(InOther.Padding, Tolerance)
		&& bApplyFeathering == InOther.bApplyFeathering
		&& FMath::IsNearlyEqual(InnerFeatherRadius, InOther.InnerFeatherRadius, Tolerance)
		&& FMath::IsNearlyEqual(OuterFeatherRadius, InOther.OuterFeatherRadius, Tolerance);
}

bool FAvaMask2DMaterialParameters::ApplyToMID(UMaterialInstanceDynamic* InMaterial) const
{
	if (!ensureAlways(InMaterial))
	{
		return false;
	}

	InMaterial->BlendMode = BlendMode;
	InMaterial->BasePropertyOverrides.bOverride_BlendMode = true;
	InMaterial->BasePropertyOverrides.BlendMode = BlendMode;

	InMaterial->SetTextureParameterValueByInfo(UE::AvaMask::Internal::TextureParameterInfo, Texture);
	InMaterial->SetScalarParameterValueByInfo(UE::AvaMask::Internal::BaseOpacityParameterInfo, FMath::Clamp(BaseOpacity, 0.0f, 1.0f));
	InMaterial->SetVectorParameterValueByInfo(UE::AvaMask::Internal::ChannelParameterInfo, ChannelAsVector);
	InMaterial->SetScalarParameterValueByInfo(UE::AvaMask::Internal::InvertParameterInfo, bInvert ? 1.f : 0.f);
	InMaterial->SetVectorParameterValueByInfo(UE::AvaMask::Internal::PaddingParameterInfo, FLinearColor(FMath::Max(0, Padding.X), FMath::Max(0, Padding.Y), 0, 0));
	InMaterial->SetVectorParameterValueByInfo(UE::AvaMask::Internal::FeatherParameterInfo, FLinearColor(bApplyFeathering ? 1.0f : 0.0f, FMath::Max(0, OuterFeatherRadius), FMath::Max(0, InnerFeatherRadius), FMath::Max(0, FMath::Max(OuterFeatherRadius, InnerFeatherRadius))));
	return true;
}

bool FAvaMask2DMaterialParameters::StoreFromMaterial(const UMaterialInterface* InMaterial)
{
	return SetFromMaterial(InMaterial
		, UE::AvaMask::Internal::TextureParameterInfo
		, UE::AvaMask::Internal::ChannelParameterInfo
		, UE::AvaMask::Internal::InvertParameterInfo
		, UE::AvaMask::Internal::BaseOpacityParameterInfo
		, UE::AvaMask::Internal::PaddingParameterInfo
		, UE::AvaMask::Internal::FeatherParameterInfo);
}

bool FAvaMask2DMaterialParameters::SetFromMaterial(
	const UMaterialInterface* InMaterial
	, const FMaterialParameterInfo& InTextureParameter
	, const FMaterialParameterInfo& InChannelParameter
	, const FMaterialParameterInfo& InInvertParameter
	, const FMaterialParameterInfo& InBaseOpacityParameter
	, const FMaterialParameterInfo& InPaddingParameter
	, const FMaterialParameterInfo& InFeatherParameter)
{
	if (!ensureAlways(InMaterial))
	{
		return false;
	}

	BlendMode = InMaterial->GetBlendMode();

	auto LogMissingParameter = [InMaterial](const FMaterialParameterInfo& InParameter)
		{
			UE_LOG(LogAvaMask, Warning, TEXT("Could not find parameter '%s' in material '%s'"), *InParameter.ToString(), *InMaterial->GetFullName());;
		};

	// Texture
	{
		UTexture* FoundTexture = nullptr;
		if (!InMaterial->GetTextureParameterValue(InTextureParameter, FoundTexture))
		{
			LogMissingParameter(InTextureParameter);
			return false;
		}
		Texture = FoundTexture;
	}

	// Base Opacity
	{
		float FoundValue = 0.0f;
		if (!InMaterial->GetScalarParameterValue(InBaseOpacityParameter, FoundValue))
		{
			LogMissingParameter(InTextureParameter);
			return false;
		}
		BaseOpacity = FoundValue;
	}

	// Channel
	{
		FLinearColor FoundValue;
		if (!InMaterial->GetVectorParameterValue(InChannelParameter, FoundValue))
		{
			LogMissingParameter(InTextureParameter);
			return false;
		}
		ChannelAsVector = FoundValue;
		Channel = UE::GeometryMask::VectorToMaskChannel(ChannelAsVector);
	}

	// Invert
	{
		float FoundValue = 0.0f;
		if (!InMaterial->GetScalarParameterValue(InInvertParameter, FoundValue))
		{
			LogMissingParameter(InTextureParameter);
			return false;
		}
		bInvert = FoundValue > 0.1;
	}

	// Padding
	{
		FLinearColor FoundValue;
		if (!InMaterial->GetVectorParameterValue(InPaddingParameter, FoundValue))
		{
			LogMissingParameter(InTextureParameter);
			return false;			
		}
		Padding = FVector2f(FoundValue.R, FoundValue.G);
	}

	// Feathering
	{
		FLinearColor FoundValue;
		if (!InMaterial->GetVectorParameterValue(InFeatherParameter, FoundValue))
		{
			LogMissingParameter(InTextureParameter);
			return false;
		}
		bApplyFeathering = !FMath::IsNearlyZero(FoundValue.R);
		OuterFeatherRadius = FoundValue.G;
		InnerFeatherRadius = FoundValue.B;
	}

	return true;
}
