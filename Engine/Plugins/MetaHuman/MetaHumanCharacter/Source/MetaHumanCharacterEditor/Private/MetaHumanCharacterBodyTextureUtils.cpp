// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterBodyTextureUtils.h"
#include "Subsystem/MetaHumanCharacterSkinMaterials.h"
#include "MetaHumanFaceTextureSynthesizer.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "GenericPlatform/GenericPlatformMath.h"

namespace UE::MetaHuman
{
	static TMap<EChestTextureType, TObjectPtr<UTexture2D>> GetChestTextures(FVector2f InSkinUVFromUI, bool bInIsFemale, EBodyTextureSize InTextureSize)
	{
		TMap<EChestTextureType, TObjectPtr<UTexture2D>> ChestTextures;

		FString GenderName = bInIsFemale ? TEXT("female") : TEXT("male");
		FString TextureTypeName = (InSkinUVFromUI[0] < 0.5) ? TEXT("002") : TEXT("001");
		FString TextureSizeName = StaticEnum<EBodyTextureSize>()->GetDisplayNameTextByIndex(uint8(InTextureSize)).ToString();

		FString ColorTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/%s_%s/%s/%s_chest_color_map_norm_sd3_linear_uint8.%s_chest_color_map_norm_sd3_linear_uint8'"), *GenderName, *TextureTypeName, *TextureSizeName, *GenderName, *GenderName);
		FString NormalTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/%s_%s/%s/%s_chest_normal_map.%s_chest_normal_map'"), *GenderName, *TextureTypeName, *TextureSizeName, *GenderName, *GenderName);
		FString RoughnessTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/%s_%s/%s/%s_chest_roughness_map.%s_chest_roughness_map'"), *GenderName, *TextureTypeName, *TextureSizeName, *GenderName, *GenderName);
		FString CavityTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/%s_%s/%s/%s_chest_cavity_map.%s_chest_cavity_map'"), *GenderName, *TextureTypeName, *TextureSizeName, *GenderName, *GenderName);

		ChestTextures.Add(EChestTextureType::Color_CHEST, LoadObject<UTexture2D>(nullptr, *ColorTexturePath));
		ChestTextures.Add(EChestTextureType::Normal_CHEST, LoadObject<UTexture2D>(nullptr, *NormalTexturePath));
		ChestTextures.Add(EChestTextureType::Roughness_CHEST, LoadObject<UTexture2D>(nullptr, *RoughnessTexturePath));
		ChestTextures.Add(EChestTextureType::Cavity_CHEST, LoadObject<UTexture2D>(nullptr, *CavityTexturePath));

		return ChestTextures;
	}

	static TMap<EBodyTextureType, TObjectPtr<UTexture2D>> GetBodyTextures(FVector2f InSkinUVFromUI, bool bInIsFemale, EBodyTextureSize InTextureSize)
	{
		TMap<EBodyTextureType, TObjectPtr<UTexture2D>> BodyTextures;

		FString GenderName = bInIsFemale ? TEXT("female") : TEXT("male");
		FString TextureTypeName = (InSkinUVFromUI[0] < 0.5) ? TEXT("002") : TEXT("001");
		FString TextureSizeName = StaticEnum<EBodyTextureSize>()->GetDisplayNameTextByIndex(uint8(InTextureSize)).ToString();

		FString ColorTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/%s_%s/%s/%s_body_color_map_norm_sd3_linear_uint8.%s_body_color_map_norm_sd3_linear_uint8'"), *GenderName, *TextureTypeName, *TextureSizeName, *GenderName, *GenderName);
		FString NormalTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/%s_%s/%s/%s_body_normal_map.%s_body_normal_map'"), *GenderName, *TextureTypeName, *TextureSizeName, *GenderName, *GenderName);
		FString RoughnessTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/%s_%s/%s/%s_body_roughness_map.%s_body_roughness_map'"), *GenderName, *TextureTypeName, *TextureSizeName, *GenderName, *GenderName);
		FString CavityTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/%s_%s/%s/%s_body_cavity_map.%s_body_cavity_map'"), *GenderName, *TextureTypeName, *TextureSizeName, *GenderName, *GenderName);
		FString UnderwearMaskTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Shared/%s/%s_body_mask_map.%s_body_mask_map'"), *TextureSizeName, *GenderName, *GenderName);
		FString ColorUnderwearTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Shared/%s/%s_underwear_color_map.%s_underwear_color_map'"), *TextureSizeName, *GenderName, *GenderName);

		BodyTextures.Add(EBodyTextureType::Basecolor, LoadObject<UTexture2D>(nullptr, *ColorTexturePath));
		BodyTextures.Add(EBodyTextureType::Normal, LoadObject<UTexture2D>(nullptr, *NormalTexturePath));
		BodyTextures.Add(EBodyTextureType::Roughness, LoadObject<UTexture2D>(nullptr, *RoughnessTexturePath));
		BodyTextures.Add(EBodyTextureType::Cavity, LoadObject<UTexture2D>(nullptr, *CavityTexturePath));
		BodyTextures.Add(EBodyTextureType::UnderwearMask, LoadObject<UTexture2D>(nullptr, *UnderwearMaskTexturePath));
		BodyTextures.Add(EBodyTextureType::Color_UNDERWEAR, LoadObject<UTexture2D>(nullptr, *ColorUnderwearTexturePath));

		return BodyTextures;
	}
} // namespace UE::MetaHuman

TMap<EChestTextureType, TObjectPtr<UTexture2D>> FMetaHumanCharacterBodyTextureUtils::GetChestTextures(const FMetaHumanCharacterSkinProperties& InSkinProperties)
{
	const FVector2f SkinUVFromUI{ InSkinProperties.U, InSkinProperties.V };

	bool bIsFemale = true; // default to female for now
	EBodyTextureSize TextureSize = EBodyTextureSize::Size_1K; // default to 1K for now

	return UE::MetaHuman::GetChestTextures(SkinUVFromUI, bIsFemale, TextureSize);
}

TMap<EBodyTextureType, TObjectPtr<UTexture2D>> FMetaHumanCharacterBodyTextureUtils::GetBodyTextures(const FMetaHumanCharacterSkinProperties& InSkinProperties)
{
	const FVector2f SkinUVFromUI{ InSkinProperties.U, InSkinProperties.V };

	bool bIsFemale = true; // default to female for now
	EBodyTextureSize TextureSize = EBodyTextureSize::Size_1K; // default to 1K for now

	return UE::MetaHuman::GetBodyTextures(SkinUVFromUI, bIsFemale, TextureSize);
}

void FMetaHumanCharacterBodyTextureUtils::GetSkinToneAndUpdateMaterials(const FMetaHumanCharacterSkinProperties& InSkinProperties,
																		const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer,
																		const FMetaHumanCharacterSkinTextureSet& InFinalSkinTextureSet,
																		const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet,
																		TNotNull<UMaterialInstanceDynamic*> InBodyMID)
{
	const FVector2f SkinUVFromUI{ InSkinProperties.U, InSkinProperties.V };
	FLinearColor LinearColorSkinTone = InFaceTextureSynthesizer.GetSkinTone(SkinUVFromUI);

	FVector3f RGBBias;
	RGBBias[0] = FMath::Pow(LinearColorSkinTone.R, 2.2) * 256;
	RGBBias[1] = FMath::Pow(LinearColorSkinTone.G, 2.2) * 256;
	RGBBias[2] = FMath::Pow(LinearColorSkinTone.B, 2.2) * 256;

	FVector3f RGBGain = InFaceTextureSynthesizer.GetBodyAlbedoGain(SkinUVFromUI);

	InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
		[&RGBBias, &RGBGain](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
		{
			Material->SetScalarParameterValue(TEXT("rbias"), RGBBias[0]);
			Material->SetScalarParameterValue(TEXT("gbias"), RGBBias[1]);
			Material->SetScalarParameterValue(TEXT("bbias"), RGBBias[2]);
			Material->SetScalarParameterValue(TEXT("rgain"), RGBGain[0]);
			Material->SetScalarParameterValue(TEXT("ggain"), RGBGain[1]);
			Material->SetScalarParameterValue(TEXT("bgain"), RGBGain[2]);
		}
	);

	InBodyMID->SetScalarParameterValue(TEXT("rbias"), RGBBias[0]);
	InBodyMID->SetScalarParameterValue(TEXT("gbias"), RGBBias[1]);
	InBodyMID->SetScalarParameterValue(TEXT("bbias"), RGBBias[2]);
	InBodyMID->SetScalarParameterValue(TEXT("rgain"), RGBGain[0]);
	InBodyMID->SetScalarParameterValue(TEXT("ggain"), RGBGain[1]);
	InBodyMID->SetScalarParameterValue(TEXT("bgain"), RGBGain[2]);

	bool bIsFemale = true; // default to female for now
	EBodyTextureSize TextureSize = EBodyTextureSize::Size_1K; // default to 1K for now

	for (const TPair<EChestTextureType, TObjectPtr<UTexture2D>>& ChestTexturePair : InFinalSkinTextureSet.Chest)
	{
		const EChestTextureType TextureType = ChestTexturePair.Key;
		const TObjectPtr<UTexture2D> Texture = ChestTexturePair.Value;

		const FString TextureTypeName = StaticEnum<EChestTextureType>()->GetAuthoredNameStringByValue(static_cast<int64>(TextureType));

		InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
			[&TextureTypeName, Texture](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
			{
				Material->SetTextureParameterValue(FName{ TextureTypeName }, Texture);
			}
		);
	}

	for (const TPair<EBodyTextureType, TObjectPtr<UTexture2D>>& BodyTexturePair : InFinalSkinTextureSet.Body)
	{
		const EBodyTextureType TextureType = BodyTexturePair.Key;
		const TObjectPtr<UTexture2D> Texture = BodyTexturePair.Value;

		const FString TextureTypeName = StaticEnum<EBodyTextureType>()->GetAuthoredNameStringByValue(static_cast<int64>(TextureType));
		InBodyMID->SetTextureParameterValue(FName(TextureTypeName), Texture);
	}
}