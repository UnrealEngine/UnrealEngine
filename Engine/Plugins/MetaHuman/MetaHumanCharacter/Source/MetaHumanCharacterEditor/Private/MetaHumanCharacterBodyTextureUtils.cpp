// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterBodyTextureUtils.h"
#include "Subsystem/MetaHumanCharacterSkinMaterials.h"
#include "MetaHumanFaceTextureSynthesizer.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "GenericPlatform/GenericPlatformMath.h"

namespace UE::MetaHuman
{
	static int32 GetMappedBodyTextureId(int32 InBodyTextureParam)
	{
		constexpr TStaticArray<int32, 7> BodyTextureMapping =
		{
			5, 18, 23, 13, 15, 11, 21 
		};

		const int32 MappedBodyTextureId = BodyTextureMapping[InBodyTextureParam];
		return MappedBodyTextureId;	
	}

	static TMap<EChestTextureType, TObjectPtr<UTexture2D>> GetChestTextures(FVector2f InSkinUVFromUI, EBodyTextureSize InTextureSize, int32 InBodyTextureParam)
	{
		TMap<EChestTextureType, TObjectPtr<UTexture2D>> ChestTextures;

		FString TextureTypeName = (InSkinUVFromUI[0] < 0.5) ? TEXT("002") : TEXT("001");
		FString TextureSizeName = StaticEnum<EBodyTextureSize>()->GetDisplayNameTextByIndex(uint8(InTextureSize)).ToString();
		int32 BodyTextureID = GetMappedBodyTextureId(InBodyTextureParam);

		FString NormalTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Body/%s/T_Chr%04d_Chest_N.T_Chr%04d_Chest_N'"), *TextureSizeName, BodyTextureID, BodyTextureID);
		FString CavityTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Body/%s/T_Chr%04d_Chest_Ca.T_Chr%04d_Chest_Ca'"), *TextureSizeName, BodyTextureID, BodyTextureID);

		// To-do these textures will be updated but default to legacy textures for now
		TextureSizeName = TEXT("1K");
		FString ColorTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/female_%s/%s/female_chest_color_map_norm_sd3_linear_uint8.female_chest_color_map_norm_sd3_linear_uint8'"), *TextureTypeName, *TextureSizeName);

		// To-do Roughness should be derived from normal and this can be removed but needs some updates to the material first
		FString RoughnessTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/female_%s/%s/female_chest_roughness_map.female_chest_roughness_map'"), *TextureTypeName, *TextureSizeName);

		ChestTextures.Add(EChestTextureType::Color_CHEST, LoadObject<UTexture2D>(nullptr, *ColorTexturePath));
		ChestTextures.Add(EChestTextureType::Normal_CHEST, LoadObject<UTexture2D>(nullptr, *NormalTexturePath));
		ChestTextures.Add(EChestTextureType::Roughness_CHEST, LoadObject<UTexture2D>(nullptr, *RoughnessTexturePath));
		ChestTextures.Add(EChestTextureType::Cavity_CHEST, LoadObject<UTexture2D>(nullptr, *CavityTexturePath));

		return ChestTextures;
	}

	static TMap<EBodyTextureType, TObjectPtr<UTexture2D>> GetBodyTextures(FVector2f InSkinUVFromUI, EBodyTextureSize InTextureSize, int32 InBodyTextureParam)
	{
		TMap<EBodyTextureType, TObjectPtr<UTexture2D>> BodyTextures;

		FString TextureTypeName = (InSkinUVFromUI[0] < 0.5) ? TEXT("002") : TEXT("001");
		FString TextureSizeName = StaticEnum<EBodyTextureSize>()->GetDisplayNameTextByIndex(uint8(InTextureSize)).ToString();
		int32 BodyTextureID = GetMappedBodyTextureId(InBodyTextureParam);

		FString NormalTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Body/%s/T_Chr%04d_Body_N.T_Chr%04d_Body_N'"), *TextureSizeName, BodyTextureID, BodyTextureID);
		FString CavityTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Body/%s/T_Chr%04d_Body_Ca.T_Chr%04d_Body_Ca'"), *TextureSizeName, BodyTextureID, BodyTextureID);

		// To-do these textures will be updated but default to legacy textures for now
		TextureSizeName = TEXT("1K");
		FString ColorTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/female_%s/%s/female_body_color_map_norm_sd3_linear_uint8.female_body_color_map_norm_sd3_linear_uint8'"), *TextureTypeName, *TextureSizeName);
		FString UnderwearMaskTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Shared/%s/female_body_mask_map.female_body_mask_map'"), *TextureSizeName);
		FString ColorUnderwearTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Shared/%s/female_underwear_color_map.female_underwear_color_map'"), *TextureSizeName);

		// To-do Roughness should be derived from normal and this can be removed but needs some updates to the material first
		FString RoughnessTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/female_%s/%s/female_body_roughness_map.female_body_roughness_map'"), *TextureTypeName, *TextureSizeName);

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
	EBodyTextureSize TextureSize = EBodyTextureSize::Size_2K; // default to 2K for now

	return UE::MetaHuman::GetChestTextures(SkinUVFromUI, TextureSize, InSkinProperties.TextureIndex);
}

TMap<EBodyTextureType, TObjectPtr<UTexture2D>> FMetaHumanCharacterBodyTextureUtils::GetBodyTextures(const FMetaHumanCharacterSkinProperties& InSkinProperties)
{
	const FVector2f SkinUVFromUI{ InSkinProperties.U, InSkinProperties.V };
	EBodyTextureSize TextureSize = EBodyTextureSize::Size_2K; // default to 2K for now

	return UE::MetaHuman::GetBodyTextures(SkinUVFromUI, TextureSize, InSkinProperties.TextureIndex);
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