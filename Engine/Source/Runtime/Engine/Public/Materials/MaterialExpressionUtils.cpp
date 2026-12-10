// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialExpressionUtils.h"

#include "Containers/EnumAsByte.h"
#include "Hash/xxhash.h"
#include "MaterialDomain.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Interfaces/ITargetPlatform.h"
#include "MaterialShared.h"
#include "VT/RuntimeVirtualTextureEnum.h"

namespace MaterialExpressionUtils
{

EMaterialSamplerType GetSamplerTypeForTexture( const UTexture* Texture, bool ForceNoVT)
{
	if (!Texture)
	{
		return SAMPLERTYPE_Color;
	}

	if (Texture->GetMaterialType() == MCT_TextureExternal)
	{
		return SAMPLERTYPE_External;
	}
	else if (Texture->LODGroup == TEXTUREGROUP_8BitData || Texture->LODGroup == TEXTUREGROUP_16BitData)
	{
		return SAMPLERTYPE_Data;
	}
			
	const bool bVirtual = ForceNoVT ? false : Texture->GetMaterialType() == MCT_TextureVirtual;

	switch (Texture->CompressionSettings)
	{
		case TC_Normalmap:
			return bVirtual ? SAMPLERTYPE_VirtualNormal : SAMPLERTYPE_Normal;
		case TC_Grayscale:
			return Texture->SRGB	? (bVirtual ?  SAMPLERTYPE_VirtualGrayscale : SAMPLERTYPE_Grayscale)
									: (bVirtual ? SAMPLERTYPE_VirtualLinearGrayscale : SAMPLERTYPE_LinearGrayscale);
		case TC_Alpha:
			return bVirtual ?  SAMPLERTYPE_VirtualAlpha : SAMPLERTYPE_Alpha;
		case TC_Masks:
			return bVirtual ?  SAMPLERTYPE_VirtualMasks : SAMPLERTYPE_Masks;
		case TC_DistanceFieldFont:
			return SAMPLERTYPE_DistanceFieldFont;
		default:
			return Texture->SRGB	? (bVirtual ? SAMPLERTYPE_VirtualColor : SAMPLERTYPE_Color) 
									: (bVirtual ? SAMPLERTYPE_VirtualLinearColor : SAMPLERTYPE_LinearColor);
	}
}

bool VerifySamplerType(const FString& TexturePathName, EMaterialSamplerType CorrectSamplerType, bool bSRGB, EMaterialSamplerType SamplerType, FString& OutErrorMessage)
{
	if (SamplerType != CorrectSamplerType)
	{
		UEnum* SamplerTypeEnum = StaticEnum<EMaterialSamplerType>();
		check(SamplerTypeEnum);

		const FString SamplerTypeDisplayName = SamplerTypeEnum->GetDisplayNameTextByValue(SamplerType).ToString();
		const FString TextureTypeDisplayName = SamplerTypeEnum->GetDisplayNameTextByValue(CorrectSamplerType).ToString();

		OutErrorMessage = FString::Printf(TEXT("Sampler type is %s, should be %s for %s"), *SamplerTypeDisplayName, *TextureTypeDisplayName, *TexturePathName);

		return false;
	}

	if ((SamplerType == SAMPLERTYPE_Normal || SamplerType == SAMPLERTYPE_Masks) && bSRGB)
	{
		UEnum* SamplerTypeEnum = StaticEnum<EMaterialSamplerType>();
		check(SamplerTypeEnum);

		const FString SamplerTypeDisplayName = SamplerTypeEnum->GetDisplayNameTextByValue(SamplerType).ToString();

		OutErrorMessage = FString::Printf(TEXT("To use '%s' as sampler type, SRGB must be disabled for %s"), *SamplerTypeDisplayName, *TexturePathName);

		return false;
	}

	return true;
}

bool VerifySamplerType(EShaderPlatform ShaderPlatform, const ITargetPlatform* TargetPlatform, const UTexture* Texture, EMaterialSamplerType SamplerType, FString& OutErrorMessage)
{
	if (!Texture)
	{
		return true;
	}

	EMaterialSamplerType CorrectSamplerType = GetSamplerTypeForTexture(Texture);
	bool bIsVirtualTextured = IsVirtualSamplerType(SamplerType);
	if (bIsVirtualTextured && !UseVirtualTexturing(ShaderPlatform))
	{
		SamplerType = GetSamplerTypeForTexture(Texture, !bIsVirtualTextured);
	}

	// Textures whose SRGB flag is updated at runtime (e.g. UMediaTexture driven by the
	// currently playing sample) should accept Color and LinearColor sampler types
	// interchangeably. Otherwise the load-time default can mismatch an authored sampler
	// before any playback has occurred and cause the material to fail compile.
	if (Texture->HasRuntimeVariableSRGB())
	{
		auto IsColorOrLinearColorFn = [](EMaterialSamplerType Type)
		{
			return Type == SAMPLERTYPE_Color
				|| Type == SAMPLERTYPE_LinearColor
				|| Type == SAMPLERTYPE_VirtualColor
				|| Type == SAMPLERTYPE_VirtualLinearColor;
		};

		if (IsColorOrLinearColorFn(CorrectSamplerType) && IsColorOrLinearColorFn(SamplerType))
		{
			return true;
		}
	}

	return VerifySamplerType(Texture->GetPathName(), CorrectSamplerType, Texture->SRGB, SamplerType, OutErrorMessage);
}

TTuple<bool, UTexture*, EMaterialSamplerType, FString> GetFontPageTexture(const UFont* Font, int32 Page, EShaderPlatform ShaderPlatform, const ITargetPlatform* TargetPlatform)
{
	UTexture* Texture = Font->Textures[Page];
	if (!Texture)
	{
		UE_LOGF(LogMaterial, Log, "Invalid font texture. Using default texture");
		Texture = GEngine->DefaultTexture;
	}
	check(Texture);

	EMaterialSamplerType ExpectedSamplerType;
	if (Texture->CompressionSettings == TC_DistanceFieldFont)
	{
		ExpectedSamplerType = SAMPLERTYPE_DistanceFieldFont;
	}
	else
	{
		ExpectedSamplerType = Texture->SRGB ? SAMPLERTYPE_Color : SAMPLERTYPE_LinearColor;
	}

	FString SamplerTypeError;
	if (!VerifySamplerType(ShaderPlatform, TargetPlatform, Texture, ExpectedSamplerType, SamplerTypeError))
	{
		return { false, nullptr, SAMPLERTYPE_MAX, SamplerTypeError };
	}

	return { true, Texture, ExpectedSamplerType, FString() };
}

bool GetRuntimeVirtualTextureUnpackProperties(ERuntimeVirtualTextureMaterialType MaterialType, int32 OutputIndex, bool bIsVirtualTextureValid, FRuntimeVirtualTextureUnpackProperties& Output)
{
	Output = FRuntimeVirtualTextureUnpackProperties{};

	switch (MaterialType)
	{
		case ERuntimeVirtualTextureMaterialType::BaseColor: Output.bIsBaseColorValid = true; break;
		case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Roughness: Output.bIsBaseColorValid = Output.bIsNormalValid = Output.bIsRoughnessValid = true; break;
		case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular: Output.bIsRoughnessValid = Output.bIsBaseColorValid = Output.bIsNormalValid = Output.bIsSpecularValid = true; break;
		case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_YCoCg: Output.bIsRoughnessValid = Output.bIsBaseColorValid = Output.bIsNormalValid = Output.bIsSpecularValid = true; break;
		case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_Mask_YCoCg: Output.bIsRoughnessValid = Output.bIsBaseColorValid = Output.bIsNormalValid = Output.bIsSpecularValid = Output.bIsMaskValid = true; break;
		case ERuntimeVirtualTextureMaterialType::Mask4: Output.bIsMask4Valid = true; break;
		case ERuntimeVirtualTextureMaterialType::WorldHeight: Output.bIsWorldHeightValid = true; break;
		case ERuntimeVirtualTextureMaterialType::Displacement: Output.bIsDisplacementValid = true; break;
	}

	switch (OutputIndex)
	{
		case 0:
			if (bIsVirtualTextureValid && Output.bIsBaseColorValid)
			{
				switch (MaterialType)
				{
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_YCoCg: [[fallthrough]];
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_Mask_YCoCg: Output.UnpackType = EVirtualTextureUnpackType::BaseColorYCoCg; break;
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Roughness: Output.UnpackType = EVirtualTextureUnpackType::BaseColorSRGB; break;
					default: Output.UnpackTarget = 0; Output.UnpackMask = 0x7; break;
				}
			}
			else
			{
				Output.ConstantVector = { 0.f, 0.f, 0.f };
			}
			break;
		case 1:
			if (bIsVirtualTextureValid && Output.bIsSpecularValid)
			{
				switch (MaterialType)
				{
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular: Output.UnpackTarget = 1; Output.UnpackMask = 0x1; break;
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_YCoCg: [[fallthrough]];
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_Mask_YCoCg: Output.UnpackTarget = 2; Output.UnpackMask = 0x1; break;
				}
			}
			else
			{
				Output.ConstantVector = { 0.5f };
			}
			break;
		case 2:
			if (bIsVirtualTextureValid && Output.bIsRoughnessValid)
			{
				switch (MaterialType)
				{
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Roughness: Output.UnpackTarget = 1; Output.UnpackMask = 0x2; break;
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular: Output.UnpackTarget = 1; Output.UnpackMask = 0x2; break;
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_YCoCg: [[fallthrough]];
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_Mask_YCoCg: Output.UnpackTarget = 2; Output.UnpackMask = 0x2; break;
				}
			}
			else
			{
				Output.ConstantVector = { 0.5f };
			}
			break;
		case 3:
			if (bIsVirtualTextureValid && Output.bIsNormalValid)
			{
				switch (MaterialType)
				{
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Roughness: Output.UnpackType = EVirtualTextureUnpackType::NormalBGR565; break;
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular: Output.UnpackType = EVirtualTextureUnpackType::NormalBC3BC3; break;
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_YCoCg: [[fallthrough]];
					case ERuntimeVirtualTextureMaterialType::BaseColor_Normal_Specular_Mask_YCoCg: Output.UnpackType = EVirtualTextureUnpackType::NormalBC5BC1; break;
				}
			}
			else
			{
				Output.ConstantVector = { 0.f, 0.f, 1.f };
			}
			break;
		case 4:
			if (bIsVirtualTextureValid && Output.bIsWorldHeightValid)
			{
				Output.UnpackType = EVirtualTextureUnpackType::HeightR16;
			}
			else
			{
				Output.ConstantVector = { 0.f };
			}
			break;
		case 5:
			if (bIsVirtualTextureValid && Output.bIsMaskValid)
			{
				Output.UnpackTarget = 2; Output.UnpackMask = 0x8;
			}
			else
			{
				Output.ConstantVector = { 1.f };
			}
			break;
		case 6:
			if (bIsVirtualTextureValid && Output.bIsDisplacementValid)
			{
				Output.UnpackType = EVirtualTextureUnpackType::DisplacementR16;
			}
			else
			{
				Output.ConstantVector = { 0.f };
			}
			break;
		case 7:
			if (bIsVirtualTextureValid && Output.bIsMask4Valid)
			{
				Output.UnpackTarget = 0; Output.UnpackMask = 0xf;
			}
			else
			{
				Output.ConstantVector = { 0.f, 0.f, 0.f, 0.f };
			}
			break;
		default:
			return false;
	}
	return true;
}

uint64 GetTextureCompileRelevantStateHash(const UTexture* Texture)
{
	if (!Texture)
	{
		return 0;
	}

	// MaterialType covers the texture dimension/class and whether it is virtual (MCT_TextureVirtual).
	// The derived sampler type covers SRGB, CompressionSettings and LODGroup - everything the
	// translator bakes into the generated sampling code.
	const EMaterialValueType MaterialType = Texture->GetMaterialType();
	const EMaterialSamplerType SamplerType = GetSamplerTypeForTexture(Texture);

	FXxHash64Builder Builder;
	Builder.Update(&MaterialType, sizeof(MaterialType));
	Builder.Update(&SamplerType, sizeof(SamplerType));
	return Builder.Finalize().Hash;
}

} // MaterialExpressionUtils
