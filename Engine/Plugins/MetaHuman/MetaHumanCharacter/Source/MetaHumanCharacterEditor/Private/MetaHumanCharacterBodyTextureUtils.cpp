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
		constexpr TStaticArray<int32, 8> BodyTextureMapping =
		{
			5, 18, 23, 12, 13, 15, 11, 21 
		};

		const int32 MappedBodyTextureId = BodyTextureMapping[InBodyTextureParam];
		return MappedBodyTextureId;	
	}

	static TMap<EBodyTextureType, TObjectPtr<UTexture2D>> GetBodyTextures(FVector2f InSkinUVFromUI, int32 InBodyTextureParam)
	{
		TMap<EBodyTextureType, TObjectPtr<UTexture2D>> BodyTextures;

		int32 SkinToneIndex  = (InSkinUVFromUI[0] < 0.5) ? 1 : 2;
		int32 BodyTextureID = GetMappedBodyTextureId(InBodyTextureParam);

		FString BodyBaseColorTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/T_Skin_V%d_Body_BC.T_Skin_V%d_Body_BC'"), SkinToneIndex, SkinToneIndex);
		FString BodyNormalTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/SurfaceDetail/T_Chr%04d_Body_N.T_Chr%04d_Body_N'"), BodyTextureID, BodyTextureID);
		FString BodyCavityTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/SurfaceDetail/T_Chr%04d_Body_Ca.T_Chr%04d_Body_Ca'"), BodyTextureID, BodyTextureID);
		FString BodyUnderwearBaseColorTexturePath = FString(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/T_Chr0000_Body_Underwear_BC.T_Chr0000_Body_Underwear_BC'"));
		FString BodyUnderwearNormalTexturePath = FString(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/T_Chr0000_Body_Underwear_N.T_Chr0000_Body_Underwear_N'"));
		FString BodyUnderwearMaskTexturePath = FString(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/T_Chr0000_Underwear_M.T_Chr0000_Underwear_M'"));
		FString ChestBaseColorTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/T_Skin_V%d_Chest_BC.T_Skin_V%d_Chest_BC'"), SkinToneIndex, SkinToneIndex);
		FString ChestNormalTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/SurfaceDetail/T_Chr%04d_Chest_N.T_Chr%04d_Chest_N'"), BodyTextureID, BodyTextureID);
		FString ChestCavityTexturePath = FString::Printf(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/SurfaceDetail/T_Chr%04d_Chest_Ca.T_Chr%04d_Chest_Ca'"), BodyTextureID, BodyTextureID);
		FString ChestUnderwearBaseColorTexturePath = FString(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/T_Chr0000_Chest_Underwear_BC.T_Chr0000_Chest_Underwear_BC'"));
		FString ChestUnderwearNormalTexturePath = FString(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Optional/BodyTextures/T_Chr0000_Chest_Underwear_N.T_Chr0000_Chest_Underwear_N'"));

		BodyTextures.Add(EBodyTextureType::Body_Basecolor, LoadObject<UTexture2D>(nullptr, *BodyBaseColorTexturePath));
		BodyTextures.Add(EBodyTextureType::Body_Normal, LoadObject<UTexture2D>(nullptr, *BodyNormalTexturePath));
		BodyTextures.Add(EBodyTextureType::Body_Cavity, LoadObject<UTexture2D>(nullptr, *BodyCavityTexturePath));
		BodyTextures.Add(EBodyTextureType::Body_Underwear_Basecolor, LoadObject<UTexture2D>(nullptr, *BodyUnderwearBaseColorTexturePath));
		BodyTextures.Add(EBodyTextureType::Body_Underwear_Normal, LoadObject<UTexture2D>(nullptr, *BodyUnderwearNormalTexturePath));
		BodyTextures.Add(EBodyTextureType::Body_Underwear_Mask, LoadObject<UTexture2D>(nullptr, *BodyUnderwearMaskTexturePath));
		BodyTextures.Add(EBodyTextureType::Chest_Basecolor, LoadObject<UTexture2D>(nullptr, *ChestBaseColorTexturePath));
		BodyTextures.Add(EBodyTextureType::Chest_Normal, LoadObject<UTexture2D>(nullptr, *ChestNormalTexturePath));
		BodyTextures.Add(EBodyTextureType::Chest_Cavity, LoadObject<UTexture2D>(nullptr, *ChestCavityTexturePath));
		BodyTextures.Add(EBodyTextureType::Chest_Underwear_Basecolor, LoadObject<UTexture2D>(nullptr, *ChestUnderwearBaseColorTexturePath));
		BodyTextures.Add(EBodyTextureType::Chest_Underwear_Normal, LoadObject<UTexture2D>(nullptr, *ChestUnderwearNormalTexturePath));

		return BodyTextures;
	}
} // namespace UE::MetaHuman

TMap<EBodyTextureType, TObjectPtr<UTexture2D>> FMetaHumanCharacterBodyTextureUtils::GetBodyTextures(const FMetaHumanCharacterSkinProperties& InSkinProperties)
{
	const FVector2f SkinUVFromUI{ InSkinProperties.U, InSkinProperties.V };

	return UE::MetaHuman::GetBodyTextures(SkinUVFromUI, InSkinProperties.BodyTextureIndex);
}

void FMetaHumanCharacterBodyTextureUtils::GetSkinToneAndUpdateMaterials(const FMetaHumanCharacterSkinProperties& InSkinProperties,
																		const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer,
																		const FMetaHumanCharacterSkinTextureSet& InFinalSkinTextureSet,
																		const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet,
																		TNotNull<UMaterialInstanceDynamic*> InBodyMID)
{
	// Update gain & bias from skin color if texture synthesis is enabled
	if (InFaceTextureSynthesizer.IsValid())
	{
		const FVector2f SkinUVFromUI{ InSkinProperties.U, InSkinProperties.V };
		FLinearColor LinearColorSkinTone = InFaceTextureSynthesizer.GetSkinTone(SkinUVFromUI);

		FVector3f RGBBias;
		RGBBias[0] = FMath::Pow(LinearColorSkinTone.R, 2.2) * 256;
		RGBBias[1] = FMath::Pow(LinearColorSkinTone.G, 2.2) * 256;
		RGBBias[2] = FMath::Pow(LinearColorSkinTone.B, 2.2) * 256;

		FVector3f RGBGain = InFaceTextureSynthesizer.GetBodyAlbedoGain(SkinUVFromUI);
		float ShowTopUnderwearParamValue = InSkinProperties.bShowTopUnderwear ? 1.0f : 0.0f;

		InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
			[&RGBBias, &RGBGain, ShowTopUnderwearParamValue](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
			{
				Material->SetScalarParameterValue(TEXT("rbias"), RGBBias[0]);
				Material->SetScalarParameterValue(TEXT("gbias"), RGBBias[1]);
				Material->SetScalarParameterValue(TEXT("bbias"), RGBBias[2]);
				Material->SetScalarParameterValue(TEXT("rgain"), RGBGain[0]);
				Material->SetScalarParameterValue(TEXT("ggain"), RGBGain[1]);
				Material->SetScalarParameterValue(TEXT("bgain"), RGBGain[2]);

				Material->SetScalarParameterValue(TEXT("Show Top Underwear"), ShowTopUnderwearParamValue);
			}
		);

		InBodyMID->SetScalarParameterValue(TEXT("rbias"), RGBBias[0]);
		InBodyMID->SetScalarParameterValue(TEXT("gbias"), RGBBias[1]);
		InBodyMID->SetScalarParameterValue(TEXT("bbias"), RGBBias[2]);
		InBodyMID->SetScalarParameterValue(TEXT("rgain"), RGBGain[0]);
		InBodyMID->SetScalarParameterValue(TEXT("ggain"), RGBGain[1]);
		InBodyMID->SetScalarParameterValue(TEXT("bgain"), RGBGain[2]);

		InBodyMID->SetScalarParameterValue(TEXT("Show Top Underwear"), ShowTopUnderwearParamValue);
	}

	for (const TPair<EBodyTextureType, TObjectPtr<UTexture2D>>& BodyTexturePair : InFinalSkinTextureSet.Body)
	{
		const EBodyTextureType TextureType = BodyTexturePair.Key;
		const TObjectPtr<UTexture2D> Texture = BodyTexturePair.Value;

		const FName TextureParameterName = FMetaHumanCharacterSkinMaterials::GetBodyTextureParameterName(TextureType);

		if (TextureType <= EBodyTextureType::Body_Underwear_Mask)
		{
			InBodyMID->SetTextureParameterValue(TextureParameterName, Texture);
		}
		else
		{
			InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>([&TextureParameterName, Texture](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
			{
				Material->SetTextureParameterValue(TextureParameterName, Texture);
			});
		}
	}
}