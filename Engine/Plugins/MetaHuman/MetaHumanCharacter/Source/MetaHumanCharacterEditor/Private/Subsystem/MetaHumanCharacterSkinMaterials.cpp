// Copyright Epic Games, Inc. All Rights Reserved.
#include "Subsystem/MetaHumanCharacterSkinMaterials.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorLog.h"

#include "Containers/Array.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/Package.h"
#include "Logging/StructuredLog.h"


#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

namespace UE::MetaHuman
{
	static bool TrySetMaterialByName(TArray<FSkeletalMaterial>& OutMaterialSlots, FName InSlotName, UMaterialInterface* InMaterial)
	{
		FSkeletalMaterial* MaterialSlot = Algo::FindBy(OutMaterialSlots, InSlotName, &FSkeletalMaterial::MaterialSlotName);
		if (MaterialSlot)
		{
			MaterialSlot->MaterialInterface = InMaterial;
		}

		return MaterialSlot != nullptr;
	}

	static UMaterialInstanceDynamic* CreateMaterialInstance(TNotNull<UMaterialInterface*> InBaseMaterial, EMetaHumanCharacterSkinPreviewMaterial InPreviewMaterialType)
	{
		// Give the new material a unique name based on the material type for easy debugging
		const FString MaterialTypeName = StaticEnum<EMetaHumanCharacterSkinPreviewMaterial>()->GetAuthoredNameStringByValue(static_cast<int64>(InPreviewMaterialType));
		const FString BaseNewMaterialName = FString::Format(TEXT("MID_{0}_{1}"), { InBaseMaterial->GetName(), MaterialTypeName });
		const FName NewMaterialName = MakeUniqueObjectName(GetTransientPackage(), UMaterialInstanceDynamic::StaticClass(), FName{ BaseNewMaterialName });

		UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(InBaseMaterial, GetTransientPackage(), NewMaterialName);
		check(MID);

		return MID;
	}

	/**
	 * Copy of UMetaHumanUtils::ShiftFoundationColor from MetaHumanTool
	 */
	static FLinearColor ShiftFoundationColor(const FLinearColor& InColor, int32 InColorIndex, int32 InShowColumns, int32 InShowRows, float InSaturationShift, float InValueShift)
	{
		float ValueIncrement = 2.0f - (float) (InColorIndex % InShowColumns);
		float SaturationIncrement = 1.0f - FMath::Floor((float) InColorIndex / (float) InShowColumns);

		FLinearColor HSVcolor = InColor.LinearRGBToHSV();
		HSVcolor.G += InSaturationShift * SaturationIncrement;
		HSVcolor.B *= 1.0f + InValueShift * ValueIncrement;

		return HSVcolor.HSVToLinearRGB().GetClamped();
	}

	static UTexture2D* GetEmptyMask()
	{
		return LoadObject<UTexture2D>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Lookdev_UHM/Common/Textures/Placeholders/T_Flat_Black_M.T_Flat_Black_M'"));
	}

	static UMaterialInterface* GetEmptyMaterial()
	{
		return LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/M_Hide.M_Hide'"));

	}
}

const FName FMetaHumanCharacterSkinMaterials::EyeLeftSlotName = TEXT("eyeLeft_shader_shader");
const FName FMetaHumanCharacterSkinMaterials::EyeRightSlotName = TEXT("eyeRight_shader_shader");
const FName FMetaHumanCharacterSkinMaterials::SalivaSlotName = TEXT("saliva_shader_shader");
const FName FMetaHumanCharacterSkinMaterials::EyeShellSlotName = TEXT("eyeshell_shader_shader");
const FName FMetaHumanCharacterSkinMaterials::EyeEdgeSlotName = TEXT("eyeEdge_shader_shader");
const FName FMetaHumanCharacterSkinMaterials::TeethSlotName = TEXT("teeth_shader_shader");
const FName FMetaHumanCharacterSkinMaterials::EyelashesSlotName = TEXT("eyelashes_shader_shader");
const FName FMetaHumanCharacterSkinMaterials::EyelashesHiLodSlotName = TEXT("eyelashes_HiLOD_shader_shader");
const FName FMetaHumanCharacterSkinMaterials::UseCavityParamName = TEXT("Use Cavity");
const FName FMetaHumanCharacterSkinMaterials::UseAnimatedMapsParamName = TEXT("Use Animated Maps");

FName FMetaHumanCharacterSkinMaterials::GetSkinMaterialSlotName(EMetaHumanCharacterSkinMaterialSlot InSlot)
{
	const TStaticArray<FName, static_cast<int32>(EMetaHumanCharacterSkinMaterialSlot::Count)> SlotToName =
	{
		TEXT("head_shader_shader"),
		TEXT("head_LOD1_shader_shader"),
		TEXT("head_LOD2_shader_shader"),
		TEXT("head_LOD3_shader_shader"),
		TEXT("head_LOD4_shader_shader"),
		TEXT("head_LOD57_shader_shader"),
	};

	return SlotToName[static_cast<int32>(InSlot)];
}

FName FMetaHumanCharacterSkinMaterials::GetFaceTextureParameterName(EFaceTextureType InTextureType)
{
	static const TMap<EFaceTextureType, FName> TextureParamNameMap =
	{
		{ EFaceTextureType::Basecolor, TEXT("Basecolor") },
		{ EFaceTextureType::Basecolor_Animated_CM1, TEXT("Basecolor Animated Delta cm1") },
		{ EFaceTextureType::Basecolor_Animated_CM2, TEXT("Basecolor Animated Delta cm2") },
		{ EFaceTextureType::Basecolor_Animated_CM3, TEXT("Basecolor Animated Delta cm3") },
		{ EFaceTextureType::Normal, TEXT("Normal") },
		{ EFaceTextureType::Normal_Animated_WM1, TEXT("Normal Animated Delta wm1") },
		{ EFaceTextureType::Normal_Animated_WM2, TEXT("Normal Animated Delta wm2") },
		{ EFaceTextureType::Normal_Animated_WM3, TEXT("Normal Animated Delta wm3") },
		{ EFaceTextureType::Cavity, TEXT("Cavity") },
	};

	return TextureParamNameMap[InTextureType];
}

FName FMetaHumanCharacterSkinMaterials::GetChestTextureParameterName(EChestTextureType InTextureType)
{
	static const TMap<EChestTextureType, FName> TextureParamNameMap =
	{
		{ EChestTextureType::Basecolor, TEXT("Color_CHEST") },
		{ EChestTextureType::Normal, TEXT("Normal_CHEST") },
		{ EChestTextureType::Roughness, TEXT("Roughness_CHEST") },
		{ EChestTextureType::Cavity, TEXT("Cavity_CHEST") },
	};
	return TextureParamNameMap[InTextureType];
}

FName FMetaHumanCharacterSkinMaterials::GetBodyTextureParameterName(EBodyTextureType InTextureType)
{
	static const TMap<EBodyTextureType, FName> TextureParamNameMap =
	{
		{ EBodyTextureType::Basecolor, TEXT("Basecolor") },
		{ EBodyTextureType::Normal, TEXT("Normal") },
		{ EBodyTextureType::Roughness, TEXT("Roughness") },
		{ EBodyTextureType::Cavity, TEXT("Cavity") },
		{ EBodyTextureType::UnderwearMask, TEXT("Underwearmask") },
		{ EBodyTextureType::Color_UNDERWEAR, TEXT("Color_UNDERWEAR") },
	};
	return TextureParamNameMap[InTextureType];
}

void FMetaHumanCharacterSkinMaterials::SetHeadMaterialsOnMesh(const FMetaHumanCharacterFaceMaterialSet& InMaterialSet, TNotNull<class USkeletalMesh*> InMesh)
{
	TArray<FSkeletalMaterial> MaterialSlots = InMesh->GetMaterials();

	InMaterialSet.ForEachSkinMaterial<UMaterialInstance>(
		[&MaterialSlots](EMetaHumanCharacterSkinMaterialSlot Slot, UMaterialInstance* Material)
		{
			UE::MetaHuman::TrySetMaterialByName(MaterialSlots, GetSkinMaterialSlotName(Slot), Material);
		}
	);

	UE::MetaHuman::TrySetMaterialByName(MaterialSlots, EyeLeftSlotName, InMaterialSet.Eyes);
	UE::MetaHuman::TrySetMaterialByName(MaterialSlots, EyeRightSlotName, InMaterialSet.Eyes);
	
	UE::MetaHuman::TrySetMaterialByName(MaterialSlots, SalivaSlotName, InMaterialSet.LacrimalFluid);
	UE::MetaHuman::TrySetMaterialByName(MaterialSlots, EyeEdgeSlotName, InMaterialSet.LacrimalFluid);
	UE::MetaHuman::TrySetMaterialByName(MaterialSlots, EyeShellSlotName, InMaterialSet.EyeShell);

	UE::MetaHuman::TrySetMaterialByName(MaterialSlots, TeethSlotName, InMaterialSet.Teeth);

	UE::MetaHuman::TrySetMaterialByName(MaterialSlots, EyelashesSlotName, InMaterialSet.Eyelashes);
	UE::MetaHuman::TrySetMaterialByName(MaterialSlots, EyelashesHiLodSlotName, InMaterialSet.EyelashesHiLods);

	InMesh->SetMaterials(MaterialSlots);
}

void FMetaHumanCharacterSkinMaterials::SetBodyMaterialOnMesh(TNotNull<class UMaterialInterface*> InBodyMaterial, TNotNull<class USkeletalMesh*> InMesh)
{
	TArray<FSkeletalMaterial> MaterialSlots = InMesh->GetMaterials();
	
	UE::MetaHuman::TrySetMaterialByName(MaterialSlots, TEXT("body_shader_shader"), InBodyMaterial);

	InMesh->SetMaterials(MaterialSlots);
}

FMetaHumanCharacterFaceMaterialSet FMetaHumanCharacterSkinMaterials::GetHeadMaterialsFromMesh(TNotNull<class USkeletalMesh*> InFaceMesh)
{
	auto GetMaterialByName = [InFaceMesh](FName SlotName) -> UMaterialInstance*
	{
		if (const FSkeletalMaterial* FoundMaterial = Algo::FindBy(InFaceMesh->GetMaterials(), SlotName, &FSkeletalMaterial::MaterialSlotName))
		{
			return Cast<UMaterialInstance>(FoundMaterial->MaterialInterface);
		}

		return nullptr;
	};

	FMetaHumanCharacterFaceMaterialSet FaceMaterialSet =
	{
		.Eyes = GetMaterialByName(EyeLeftSlotName),
		.EyeShell = GetMaterialByName(EyeShellSlotName),
		.LacrimalFluid = GetMaterialByName(SalivaSlotName),
		.Teeth = GetMaterialByName(TeethSlotName),
		.Eyelashes = GetMaterialByName(EyelashesSlotName),
		.EyelashesHiLods = GetMaterialByName(EyelashesHiLodSlotName),
	};

	for (EMetaHumanCharacterSkinMaterialSlot SkinMaterialSlot : TEnumRange<EMetaHumanCharacterSkinMaterialSlot>())
	{
		const FName SlotName = GetSkinMaterialSlotName(SkinMaterialSlot);
		if (UMaterialInstance* SkinMaterial = GetMaterialByName(SlotName))
		{
			FaceMaterialSet.Skin.Emplace(SkinMaterialSlot, SkinMaterial);
		}
	}

	return FaceMaterialSet;
}

void FMetaHumanCharacterSkinMaterials::ApplySkinAccentParameterToMaterial(
	const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet,
	EMetaHumanCharacterAccentRegion InRegion,
	EMetaHumanCharacterAccentRegionParameter InParameter,
	float InValue)
{
	const FString RegionName = StaticEnum<EMetaHumanCharacterAccentRegion>()->GetAuthoredNameStringByValue(static_cast<int64>(InRegion));
	const FString ParamName = StaticEnum<EMetaHumanCharacterAccentRegionParameter>()->GetAuthoredNameStringByValue(static_cast<int64_t>(InParameter));

	const FString MaterialParameterName = FString::Format(TEXT("SA_{0}{1}"), { RegionName, ParamName });

	InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
		[&MaterialParameterName, InValue](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
		{
			Material->SetScalarParameterValue(*MaterialParameterName, InValue);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplySkinAccentsToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterAccentRegions& InAccents)
{
	// Update the Accent Region Parameters
	for (EMetaHumanCharacterAccentRegion AccentRegion : TEnumRange<EMetaHumanCharacterAccentRegion>())
	{
		const FString AccentRegionName = StaticEnum<EMetaHumanCharacterAccentRegion>()->GetAuthoredNameStringByValue(static_cast<int64>(AccentRegion));
		if (const FStructProperty* AccentRegionProperty = FindFProperty<FStructProperty>(FMetaHumanCharacterAccentRegions::StaticStruct(), *AccentRegionName))
		{
			if (const FMetaHumanCharacterAccentRegionProperties* AccentRegionValues = AccentRegionProperty->ContainerPtrToValuePtr<FMetaHumanCharacterAccentRegionProperties>(&InAccents))
			{
				ApplySkinAccentParameterToMaterial(InFaceMaterialSet, AccentRegion, EMetaHumanCharacterAccentRegionParameter::Lightness, AccentRegionValues->Lightness);
				ApplySkinAccentParameterToMaterial(InFaceMaterialSet, AccentRegion, EMetaHumanCharacterAccentRegionParameter::Redness, AccentRegionValues->Redness);
				ApplySkinAccentParameterToMaterial(InFaceMaterialSet, AccentRegion, EMetaHumanCharacterAccentRegionParameter::Saturation, AccentRegionValues->Saturation);
			}
		}
	}
}

void FMetaHumanCharacterSkinMaterials::ApplyFrecklesMaskToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, EMetaHumanCharacterFrecklesMask InMask)
{
	UTexture* FrecklesTexture = nullptr;

	switch (InMask)
	{
		case EMetaHumanCharacterFrecklesMask::Type1:
			FrecklesTexture = LoadObject<UTexture>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/ArtistDelights/Freckles/T_Freckles_001.T_Freckles_001'"));
			break;

		case EMetaHumanCharacterFrecklesMask::Type2:
			FrecklesTexture = LoadObject<UTexture>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/ArtistDelights/Freckles/T_Freckles_002.T_Freckles_002'"));
			break;

		case EMetaHumanCharacterFrecklesMask::Type3:
			FrecklesTexture = LoadObject<UTexture>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/ArtistDelights/Freckles/T_Freckles_003.T_Freckles_003'"));
			break;

		case EMetaHumanCharacterFrecklesMask::None:
		default:
			break;
	}

	const float FrecklesParam = (FrecklesTexture != nullptr) ? 1.0f : 0.0f;

	InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
		[FrecklesParam, FrecklesTexture](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
		{
			Material->SetScalarParameterValue(TEXT("Freckles"), FrecklesParam);
			Material->SetTextureParameterValue(TEXT("FrecklesMask"), FrecklesTexture);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyFrecklesParameterToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, EMetaHumanCharacterFrecklesParameter InFrecklesParam, float InValue)
{
	const FString ParamName = StaticEnum<EMetaHumanCharacterFrecklesParameter>()->GetAuthoredNameStringByValue(static_cast<int64>(InFrecklesParam));
	const FString MaterialParameterName = FString::Format(TEXT("Freckles{0}"), { ParamName });

	InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
		[&MaterialParameterName, InValue](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
		{
			Material->SetScalarParameterValue(FName{ MaterialParameterName }, InValue);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyFrecklesToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterFrecklesProperties& InFrecklesProperties)
{
	FMetaHumanCharacterSkinMaterials::ApplyFrecklesMaskToMaterial(InFaceMaterialSet, InFrecklesProperties.Mask);

	for (EMetaHumanCharacterFrecklesParameter FrecklesParam : TEnumRange<EMetaHumanCharacterFrecklesParameter>())
	{
		const FString FrecklesParamName = StaticEnum<EMetaHumanCharacterFrecklesParameter>()->GetAuthoredNameStringByValue(static_cast<int64>(FrecklesParam));
		if (const FFloatProperty* FrecklesParamProperty = FindFProperty<FFloatProperty>(FMetaHumanCharacterFrecklesProperties::StaticStruct(), *FrecklesParamName))
		{
			const float& ParamValue = FrecklesParamProperty->GetPropertyValue_InContainer(&InFrecklesProperties);
			ApplyFrecklesParameterToMaterial(InFaceMaterialSet, FrecklesParam, ParamValue);
		}
	}
}

void FMetaHumanCharacterSkinMaterials::ApplyFoundationMakeupToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterFoundationMakeupProperties& InFoundationMakeupProperties)
{
	UTexture* FoundationMask = UE::MetaHuman::GetEmptyMask();

	if (InFoundationMakeupProperties.bApplyFoundation)
	{
		FoundationMask = LoadObject<UTexture>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/ArtistDelights/Foundation/T_FoundationConcealer_001.T_FoundationConcealer_001'"));
	}

	InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
		[FoundationMask, &InFoundationMakeupProperties](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
		{
			Material->SetTextureParameterValue(TEXT("Makeup FoundationConcealer Mask"), FoundationMask);
			Material->SetVectorParameterValue(TEXT("Makeup Foundation Color"), InFoundationMakeupProperties.Color);
			Material->SetScalarParameterValue(TEXT("Makeup Foundation Roughness"), InFoundationMakeupProperties.Roughness);
			Material->SetScalarParameterValue(TEXT("Makeup Foundation Opacity"), InFoundationMakeupProperties.Intensity);
			Material->SetVectorParameterValue(TEXT("Makeup Concealer Color"), UE::MetaHuman::ShiftFoundationColor(InFoundationMakeupProperties.Color, 0, 1, 1, 1.0f, 1.0f));
			Material->SetScalarParameterValue(TEXT("Makeup Concealer Opacity"), InFoundationMakeupProperties.Concealer);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyEyeMakeupToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterEyeMakeupProperties& InEyeMakeupProperties)
{
	UTexture* EyeMaskTexture = UE::MetaHuman::GetEmptyMask();

	if (InEyeMakeupProperties.Type != EMetaHumanCharacterEyeMakeupType::None)
	{
		const FString EyeMaskTypeName = StaticEnum<EMetaHumanCharacterEyeMakeupType>()->GetAuthoredNameStringByValue(static_cast<int64>(InEyeMakeupProperties.Type));
		const FString EyeMaskTextureName = FString::Format(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/ArtistDelights/EyeMakeup/T_EyeMakeup_{0}.T_EyeMakeup_{0}'"), { EyeMaskTypeName });

		EyeMaskTexture = LoadObject<UTexture>(nullptr, *EyeMaskTextureName);
		check(EyeMaskTexture);
	}

	InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
		[EyeMaskTexture, &InEyeMakeupProperties](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
		{
			Material->SetTextureParameterValue(TEXT("Makeup EyeMask"), EyeMaskTexture);
			Material->SetVectorParameterValue(TEXT("Makeup Eye Primary Color"), InEyeMakeupProperties.PrimaryColor);
			Material->SetVectorParameterValue(TEXT("Makeup Eye Secondary Color"), InEyeMakeupProperties.SecondaryColor);
			Material->SetScalarParameterValue(TEXT("Makeup Eye Primary Roughness"), InEyeMakeupProperties.Roughness);
			Material->SetScalarParameterValue(TEXT("Makeup Eye Secondary Roughness"), InEyeMakeupProperties.Roughness);
			Material->SetScalarParameterValue(TEXT("Makeup Eye Primary Opacity"), InEyeMakeupProperties.Transparency);
			Material->SetScalarParameterValue(TEXT("Makeup Eye Secondary Opacity"), InEyeMakeupProperties.Transparency);
			Material->SetScalarParameterValue(TEXT("Makeup Eye Primary Metallic"), InEyeMakeupProperties.Metalness);
			Material->SetScalarParameterValue(TEXT("Makeup Eye Secondary Metallic"), InEyeMakeupProperties.Metalness);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyBlushMakeupToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterBlushMakeupProperties& InBlushMakeupProperties)
{
	UTexture* BlushMaskTexture = UE::MetaHuman::GetEmptyMask();

	if (InBlushMakeupProperties.Type != EMetaHumanCharacterBlushMakeupType::None)
	{
		const FString BlushMaskTypeName = StaticEnum<EMetaHumanCharacterBlushMakeupType>()->GetAuthoredNameStringByValue(static_cast<int64>(InBlushMakeupProperties.Type));
		const FString BlushMaskTexureName = FString::Format(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/ArtistDelights/BlushMakeup/T_BlushMakeup_{0}.T_BlushMakeup_{0}'"), { BlushMaskTypeName });

		BlushMaskTexture = LoadObject<UTexture>(nullptr, *BlushMaskTexureName);
		check(BlushMaskTexture);
	}

	InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
		[BlushMaskTexture, &InBlushMakeupProperties](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
		{
			Material->SetTextureParameterValue(TEXT("Makeup Blusher Mask"), BlushMaskTexture);
			Material->SetVectorParameterValue(TEXT("Makeup Blusher Color"), InBlushMakeupProperties.Color);
			Material->SetScalarParameterValue(TEXT("Makeup Blusher Opacity"), InBlushMakeupProperties.Intensity);
			Material->SetScalarParameterValue(TEXT("Makeup Blusher Roughness"), InBlushMakeupProperties.Roughness);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyLipsMakeupToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterLipsMakeupProperties& InLipsMakeupProperties)
{
	UTexture* LipsMaskTexture = UE::MetaHuman::GetEmptyMask();

	if (InLipsMakeupProperties.Type != EMetaHumanCharacterLipsMakeupType::None)
	{
		const FString LipsMaskTypeName = StaticEnum<EMetaHumanCharacterLipsMakeupType>()->GetAuthoredNameStringByValue(static_cast<int64>(InLipsMakeupProperties.Type));
		const FString LipsMaskTextureName = FString::Format(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/ArtistDelights/LipsMakeup/T_LipsMakeup_{0}.T_LipsMakeup_{0}'"), { LipsMaskTypeName } );

		LipsMaskTexture = LoadObject<UTexture>(nullptr, *LipsMaskTextureName);
		check(LipsMaskTexture);
	}

	InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
		[LipsMaskTexture, InLipsMakeupProperties](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
		{
			Material->SetTextureParameterValue(TEXT("Makeup Lipstick Mask"), LipsMaskTexture);
			Material->SetVectorParameterValue(TEXT("Makeup Lipstick Color"), InLipsMakeupProperties.Color);
			Material->SetScalarParameterValue(TEXT("Makeup Lipstick Opacity"), InLipsMakeupProperties.Transparency);
			Material->SetScalarParameterValue(TEXT("Makeup Lipstick Roughness"), InLipsMakeupProperties.Roughness);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplySynthesizedTexturesToFaceMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const TMap<EFaceTextureType, TObjectPtr<UTexture2D>>& InSynthesizedFaceTextures)
{
	if (InSynthesizedFaceTextures.Num() != static_cast<int32>(EFaceTextureType::Count))
	{
		UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Invalid number of synthesized face textures {InSynthesizedFaceTexturesNum}", InSynthesizedFaceTextures.Num());
		return;
	}

	for (EFaceTextureType TextureType : TEnumRange<EFaceTextureType>())
	{
		InFaceMaterialSet.ForEachSkinMaterial<UMaterialInstanceDynamic>(
			[TextureType, &InSynthesizedFaceTextures](EMetaHumanCharacterSkinMaterialSlot, UMaterialInstanceDynamic* Material)
			{
				const FName ParameterName = GetFaceTextureParameterName(TextureType);
				Material->SetTextureParameterValue(ParameterName, InSynthesizedFaceTextures[TextureType]);
			}
		);
	}
}

void FMetaHumanCharacterSkinMaterials::ApplyEyeIrisMaskToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, EMetaHumanCharacterEyesIrisPattern InIrisType)
{
	const TCHAR IrisType = TEXT('A') + static_cast<uint8>(InIrisType);

	const FString IrisMaskTextureName = FString::Format(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Lookdev_UHM/Eye/Textures/Iris/T_Iris_{0}_M.T_Iris_{0}_M'"), { FString{}.AppendChar(IrisType) } );
	const FString IrisNormaTextureName = FString::Format(TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Lookdev_UHM/Eye/Textures/Iris/T_Iris_{0}_N.T_Iris_{0}_N'"), { FString{}.AppendChar(IrisType) } );

	UTexture* IrisMaskTexture = LoadObject<UTexture>(nullptr, *IrisMaskTextureName);
	UTexture* IrisNormalTexture = LoadObject<UTexture>(nullptr, *IrisNormaTextureName);

	check(IrisMaskTexture);
	check(IrisNormalTexture);

	InFaceMaterialSet.ForEachEyeMaterial<UMaterialInstanceDynamic>(
		[IrisMaskTexture, IrisNormalTexture](UMaterialInstanceDynamic* Material)
		{
			Material->SetTextureParameterValue(TEXT("Iris Pattern Masks"), IrisMaskTexture);
			Material->SetTextureParameterValue(TEXT("Iris Normal"), IrisNormalTexture);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyEyeIrisPropertiesToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterEyeIrisProperties& InIrisProperties)
{
	// TODO: Support editing eye left and right
	ApplyEyeIrisMaskToMaterial(InFaceMaterialSet, InIrisProperties.IrisPattern);

	InFaceMaterialSet.ForEachEyeMaterial<UMaterialInstanceDynamic>(
		[&InIrisProperties](UMaterialInstanceDynamic* InMaterial)
		{
			InMaterial->SetScalarParameterValue(TEXT("Iris Rotation"), InIrisProperties.IrisRotation);
			InMaterial->SetScalarParameterValue(TEXT("Iris Primary Color Hue"), InIrisProperties.PrimaryColorU);
			InMaterial->SetScalarParameterValue(TEXT("Iris Primary Color Value"), InIrisProperties.PrimaryColorV);
			InMaterial->SetScalarParameterValue(TEXT("Iris Secondary Color Hue"), InIrisProperties.SecondaryColorU);
			InMaterial->SetScalarParameterValue(TEXT("Iris Secondary Color Value"), InIrisProperties.SecondaryColorV);
			InMaterial->SetScalarParameterValue(TEXT("Iris Color Blend Coverage"), InIrisProperties.ColorBlend);
			InMaterial->SetScalarParameterValue(TEXT("Iris Color Blend Coverage Softness"), InIrisProperties.ColorBlendSoftness);
			InMaterial->SetScalarParameterValue(TEXT("Iris Color Blend Switch"), static_cast<float>(InIrisProperties.BlendMethod));
			InMaterial->SetScalarParameterValue(TEXT("Iris Shadow Details Amount"), InIrisProperties.ShadowDetails);
			InMaterial->SetScalarParameterValue(TEXT("Limbal Ring Size"), InIrisProperties.LimbalRingSize);
			InMaterial->SetScalarParameterValue(TEXT("Limbal Ring Softness"), InIrisProperties.LimbalRingSoftness);
			InMaterial->SetVectorParameterValue(TEXT("Limbal Ring Color (Mult)"), InIrisProperties.LimbalRingColor);
			InMaterial->SetScalarParameterValue(TEXT("Iris Global Saturation"), InIrisProperties.GlobalSaturation);
			InMaterial->SetVectorParameterValue(TEXT("Iris Color Multiply"), InIrisProperties.GlobalTint);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyEyePupilPropertiesToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterEyePupilProperties& InPupilProperties)
{
	InFaceMaterialSet.ForEachEyeMaterial<UMaterialInstanceDynamic>(
		[&InPupilProperties](UMaterialInstanceDynamic* InMaterial)
		{
			InMaterial->SetScalarParameterValue(TEXT("Pupil Dilation"), InPupilProperties.Dilation);
			InMaterial->SetScalarParameterValue(TEXT("Pupil Feather Strength"), InPupilProperties.Feather);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyEyeCorneaPropertiesToMateria(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterEyeCorneaProperties& InCorneaProperties)
{
	InFaceMaterialSet.ForEachEyeMaterial<UMaterialInstanceDynamic>(
		[&InCorneaProperties](UMaterialInstanceDynamic* InMaterial)
		{
			InMaterial->SetScalarParameterValue(TEXT("Cornea Size"), InCorneaProperties.Size);
			InMaterial->SetScalarParameterValue(TEXT("Corneal Limbus Softness"), InCorneaProperties.LimbusSoftness);
			InMaterial->SetVectorParameterValue(TEXT("Corneal Limbus Color (Mult)"), InCorneaProperties.LimbusColor);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyEyeScleraPropertiesToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterEyeScleraProperties& InScleraProperties)
{
	InFaceMaterialSet.ForEachEyeMaterial<UMaterialInstanceDynamic>(
		[&InScleraProperties](UMaterialInstanceDynamic* InMaterial)
		{
			InMaterial->SetScalarParameterValue(TEXT("Sclera Rotation"), InScleraProperties.Rotation);
			InMaterial->SetVectorParameterValue(TEXT("Sclera Color Multiply"), InScleraProperties.Tint);
			InMaterial->SetScalarParameterValue(TEXT("Sclera Transmission Spread"), InScleraProperties.TransmissionSpread);
			InMaterial->SetVectorParameterValue(TEXT("Sclera Transmission Color (Mult)"), InScleraProperties.TransmissionColor);
			InMaterial->SetScalarParameterValue(TEXT("Sclera Irritation Veins Opacity"), InScleraProperties.VascularityIntensity);
			InMaterial->SetScalarParameterValue(TEXT("Sclera Irritation Area Size"), InScleraProperties.VascularityCoverage);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyEyeSettingsToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterEyesSettings& InEyeSettings)
{
	ApplyEyeIrisPropertiesToMaterial(InFaceMaterialSet, InEyeSettings.Iris);
	ApplyEyePupilPropertiesToMaterial(InFaceMaterialSet, InEyeSettings.Pupil);
	ApplyEyeCorneaPropertiesToMateria(InFaceMaterialSet, InEyeSettings.Cornea);
	ApplyEyeScleraPropertiesToMaterial(InFaceMaterialSet, InEyeSettings.Sclera);
}

void FMetaHumanCharacterSkinMaterials::GetDefaultEyeSettings(FMetaHumanCharacterEyesSettings& OutEyeSettings)
{
	// TODO: find a way to not have this hard coded values

	UMaterialInterface* EyeMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Eye_MHC.MI_Eye_MHC'"));
	check(EyeMaterial);

	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Rotation"), OutEyeSettings.Iris.IrisRotation));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Primary Color Hue"), OutEyeSettings.Iris.PrimaryColorU));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Primary Color Value"), OutEyeSettings.Iris.PrimaryColorV));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Secondary Color Hue"), OutEyeSettings.Iris.SecondaryColorU));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Secondary Color Value"), OutEyeSettings.Iris.SecondaryColorV));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Color Blend Coverage"), OutEyeSettings.Iris.ColorBlend));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Color Blend Coverage Softness"), OutEyeSettings.Iris.ColorBlendSoftness));

	float BlendMethod = 0.0f;
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Color Blend Switch"), BlendMethod));
	OutEyeSettings.Iris.BlendMethod = (BlendMethod < 0.5f) ? EMetaHumanCharacterEyesBlendMethod::Radial : EMetaHumanCharacterEyesBlendMethod::Structural;

	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Shadow Details Amount"), OutEyeSettings.Iris.ShadowDetails));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Limbal Ring Size"), OutEyeSettings.Iris.LimbalRingSize));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Limbal Ring Softness"), OutEyeSettings.Iris.LimbalRingSoftness));
	verify(EyeMaterial->GetVectorParameterValue(TEXT("Limbal Ring Color (Mult)"), OutEyeSettings.Iris.LimbalRingColor));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Limbal Ring Softness"), OutEyeSettings.Iris.LimbalRingSoftness));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Iris Global Saturation"), OutEyeSettings.Iris.GlobalSaturation));
	verify(EyeMaterial->GetVectorParameterValue(TEXT("Iris Color Multiply"), OutEyeSettings.Iris.GlobalTint));

	verify(EyeMaterial->GetScalarParameterValue(TEXT("Pupil Dilation"), OutEyeSettings.Pupil.Dilation));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Pupil Feather Strength"), OutEyeSettings.Pupil.Feather));

	verify(EyeMaterial->GetScalarParameterValue(TEXT("Cornea Size"), OutEyeSettings.Cornea.Size));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Corneal Limbus Softness"), OutEyeSettings.Cornea.LimbusSoftness));
	verify(EyeMaterial->GetVectorParameterValue(TEXT("Corneal Limbus Color (Mult)"), OutEyeSettings.Cornea.LimbusColor));

	verify(EyeMaterial->GetScalarParameterValue(TEXT("Sclera Rotation"), OutEyeSettings.Sclera.Rotation));
	verify(EyeMaterial->GetVectorParameterValue(TEXT("Sclera Color Multiply"), OutEyeSettings.Sclera.Tint));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Sclera Transmission Spread"), OutEyeSettings.Sclera.TransmissionSpread));
	verify(EyeMaterial->GetVectorParameterValue(TEXT("Sclera Transmission Color (Mult)"), OutEyeSettings.Sclera.TransmissionColor));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Sclera Irritation Veins Opacity"), OutEyeSettings.Sclera.VascularityIntensity));
	verify(EyeMaterial->GetScalarParameterValue(TEXT("Sclera Irritation Area Size"), OutEyeSettings.Sclera.VascularityCoverage));

}

void FMetaHumanCharacterSkinMaterials::ApplyEyelashesPropertiesToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterEyelashesProperties& InEyelashesProperties)
{
	UTexture* EyelashesMask = GetEyelashesMask(InEyelashesProperties);

	InFaceMaterialSet.ForEachEyelashMaterial<UMaterialInstanceDynamic>(
		[EyelashesMask, &InEyelashesProperties](UMaterialInstanceDynamic* EyelashesMaterial)
		{
			EyelashesMaterial->SetTextureParameterValue(TEXT("Texture"), EyelashesMask);
			EyelashesMaterial->SetVectorParameterValue(TEXT("DyeColor"), InEyelashesProperties.DyeColor);
			EyelashesMaterial->SetScalarParameterValue(TEXT("Roughness"), InEyelashesProperties.Roughness);
			EyelashesMaterial->SetScalarParameterValue(TEXT("HairMelanin"), InEyelashesProperties.Melanin);
			EyelashesMaterial->SetScalarParameterValue(TEXT("HairRedness"), InEyelashesProperties.Redness);
		}
	);
}

void FMetaHumanCharacterSkinMaterials::ApplyTeethPropertiesToMaterial(const FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet, const FMetaHumanCharacterTeethProperties& InTeethProperties)
{
	if (UMaterialInstanceDynamic* TeethMaterial = Cast<UMaterialInstanceDynamic>(InFaceMaterialSet.Teeth))
	{
		TeethMaterial->SetVectorParameterValue(TEXT("Teeth Basecolor Multiply"), InTeethProperties.TeethColor);
		TeethMaterial->SetVectorParameterValue(TEXT("Gums Basecolor Multiply"), InTeethProperties.GumColor);		
		TeethMaterial->SetVectorParameterValue(TEXT("Plaque Basecolor Multiply"), InTeethProperties.PlaqueColor);
		TeethMaterial->SetScalarParameterValue(TEXT("Plaque Amount"), InTeethProperties.PlaqueAmount);
	}
}

UTexture2D* FMetaHumanCharacterSkinMaterials::GetEyelashesMask(const FMetaHumanCharacterEyelashesProperties& InEyelashesProperties)
{
	UTexture2D* EyelashesMask = UE::MetaHuman::GetEmptyMask();
	
	switch (InEyelashesProperties.Type)
	{
	case EMetaHumanCharacterEyelashesType::Sparse:
		EyelashesMask = LoadObject<UTexture2D>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Eyelashes/T_Eyelashes_S_Sparse_Coverage.T_Eyelashes_S_Sparse_Coverage'"));
		break;

	case EMetaHumanCharacterEyelashesType::ShortFine:
		EyelashesMask = LoadObject<UTexture2D>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Eyelashes/T_Eyelashes_S_Fine_Coverage.T_Eyelashes_S_Fine_Coverage'"));
		break;

	case EMetaHumanCharacterEyelashesType::Thin:
		EyelashesMask = LoadObject<UTexture2D>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Eyelashes/T_Eyelashes_S_Thin_Coverage.T_Eyelashes_S_Thin_Coverage'"));
		break;

	case EMetaHumanCharacterEyelashesType::SlightCurl:
		EyelashesMask = LoadObject<UTexture2D>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Eyelashes/T_Eyelashes_L_SlightCurl_Coverage.T_Eyelashes_L_SlightCurl_Coverage'"));
		break;

	case EMetaHumanCharacterEyelashesType::LongCurl:
		EyelashesMask = LoadObject<UTexture2D>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Eyelashes/T_Eyelashes_L_Curl_Coverage.T_Eyelashes_L_Curl_Coverage'"));
		break;

	case EMetaHumanCharacterEyelashesType::ThickCurl:
		EyelashesMask = LoadObject<UTexture2D>(nullptr, TEXT("/Script/Engine.Texture2D'/" UE_PLUGIN_NAME "/Textures/Eyelashes/T_Eyelashes_L_ThickCurl_Coverage.T_Eyelashes_L_ThickCurl_Coverage'"));
		break;

	case EMetaHumanCharacterEyelashesType::None:
	default:
		break;
	}	
	
	return EyelashesMask;
}

FMetaHumanCharacterFaceMaterialSet FMetaHumanCharacterSkinMaterials::GetHeadPreviewMaterialInstance(EMetaHumanCharacterSkinPreviewMaterial InPreviewMaterialType)
{
	UMaterialInterface* BaseHeadMaterialLOD0 = nullptr;
	UMaterialInterface* BaseHeadMaterialLOD1 = nullptr;
	UMaterialInterface* BaseHeadMaterialLOD2 = nullptr;
	UMaterialInterface* BaseHeadMaterialLOD3 = nullptr;
	UMaterialInterface* BaseHeadMaterialLOD4 = nullptr;
	UMaterialInterface* BaseHeadMaterialLOD57 = nullptr;
	UMaterialInterface* BaseEyeMaterial = nullptr;
	UMaterialInterface* BaseLacrimalFluidMaterial = nullptr;
	UMaterialInterface* BaseEyeOcclusionMaterial = nullptr;
	UMaterialInterface* BaseTeethMaterial = nullptr;
	UMaterialInterface* BaseEyelashesMaterialLOD0 = nullptr;
	UMaterialInterface* BaseEyelashesMaterialHiLODs = nullptr;

	// TODO: Figure out a way to not have these hard coded paths here, maybe using a config file

	switch (InPreviewMaterialType)
	{
		case EMetaHumanCharacterSkinPreviewMaterial::Default:
			BaseHeadMaterialLOD0 = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_GrayTexture_Head.M_GrayTexture_Head'"));
			BaseHeadMaterialLOD1 = BaseHeadMaterialLOD0;
			BaseHeadMaterialLOD2 = BaseHeadMaterialLOD0;
			BaseHeadMaterialLOD3 = BaseHeadMaterialLOD0;
			BaseHeadMaterialLOD4 = BaseHeadMaterialLOD0;
			BaseHeadMaterialLOD57 = BaseHeadMaterialLOD0;
			BaseEyeMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_GrayTexture_Eyes.M_GrayTexture_Eyes'"));
			BaseTeethMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_GrayTexture_Teeth.M_GrayTexture_Teeth'"));
			BaseLacrimalFluidMaterial = UE::MetaHuman::GetEmptyMaterial();
			BaseEyeOcclusionMaterial = UE::MetaHuman::GetEmptyMaterial();
			BaseEyelashesMaterialLOD0 = UE::MetaHuman::GetEmptyMaterial();
			BaseEyelashesMaterialHiLODs = UE::MetaHuman::GetEmptyMaterial();
			break;

		case EMetaHumanCharacterSkinPreviewMaterial::Editable:
		case EMetaHumanCharacterSkinPreviewMaterial::Clay:
			BaseHeadMaterialLOD0 = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Skin_Head_UI_LOD0.MI_Skin_Head_UI_LOD0'"));
			BaseHeadMaterialLOD1 = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Skin_Head_UI_LOD1.MI_Skin_Head_UI_LOD1'"));
			BaseHeadMaterialLOD2 = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Skin_Head_UI_LOD2.MI_Skin_Head_UI_LOD2'"));
			BaseHeadMaterialLOD3 = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Skin_Head_UI_LOD3.MI_Skin_Head_UI_LOD3'"));
			BaseHeadMaterialLOD4 = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Skin_Head_UI_LOD4.MI_Skin_Head_UI_LOD4'"));
			BaseHeadMaterialLOD57 = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Skin_Head_UI_LOD57.MI_Skin_Head_UI_LOD57'"));
			BaseEyeMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Eye_MHC.MI_Eye_MHC'"));
			BaseLacrimalFluidMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Lookdev_UHM/Eye/Materials/MI_eye_lacrimal_fluid_unified.MI_eye_lacrimal_fluid_unified'"));
			BaseEyeOcclusionMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Lookdev_UHM/Eye/Materials/MI_eye_occlusion_unified.MI_eye_occlusion_unified'"));
			BaseTeethMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Teeth_MHC_UI.MI_Teeth_MHC_UI'"));
			BaseEyelashesMaterialLOD0 = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Eyelashes_LowerLODs.MI_Eyelashes_LowerLODs'"));
			BaseEyelashesMaterialHiLODs = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Eyelashes_HigherLODs.MI_Eyelashes_HigherLODs'"));
			break;

		default:
			break;
	};

	check(BaseHeadMaterialLOD0);
	check(BaseHeadMaterialLOD1);
	check(BaseHeadMaterialLOD2);
	check(BaseHeadMaterialLOD3);
	check(BaseHeadMaterialLOD4);
	check(BaseHeadMaterialLOD57);
	check(BaseEyeMaterial);
	check(BaseLacrimalFluidMaterial);
	check(BaseEyeOcclusionMaterial);
	check(BaseTeethMaterial);
	check(BaseEyelashesMaterialLOD0);
	check(BaseEyelashesMaterialHiLODs);

	return FMetaHumanCharacterFaceMaterialSet
	{
		.Skin =
		{
			{ EMetaHumanCharacterSkinMaterialSlot::LOD0, UE::MetaHuman::CreateMaterialInstance(BaseHeadMaterialLOD0, InPreviewMaterialType) },
			{ EMetaHumanCharacterSkinMaterialSlot::LOD1, UE::MetaHuman::CreateMaterialInstance(BaseHeadMaterialLOD1, InPreviewMaterialType) },
			{ EMetaHumanCharacterSkinMaterialSlot::LOD2, UE::MetaHuman::CreateMaterialInstance(BaseHeadMaterialLOD2, InPreviewMaterialType) },
			{ EMetaHumanCharacterSkinMaterialSlot::LOD3, UE::MetaHuman::CreateMaterialInstance(BaseHeadMaterialLOD3, InPreviewMaterialType) },
			{ EMetaHumanCharacterSkinMaterialSlot::LOD4, UE::MetaHuman::CreateMaterialInstance(BaseHeadMaterialLOD4, InPreviewMaterialType) },
			{ EMetaHumanCharacterSkinMaterialSlot::LOD5to7, UE::MetaHuman::CreateMaterialInstance(BaseHeadMaterialLOD57, InPreviewMaterialType) },
		},
		.Eyes = UE::MetaHuman::CreateMaterialInstance(BaseEyeMaterial, InPreviewMaterialType),
		.EyeShell = UE::MetaHuman::CreateMaterialInstance(BaseEyeOcclusionMaterial, InPreviewMaterialType),
		.LacrimalFluid = UE::MetaHuman::CreateMaterialInstance(BaseLacrimalFluidMaterial, InPreviewMaterialType),
		.Teeth = UE::MetaHuman::CreateMaterialInstance(BaseTeethMaterial, InPreviewMaterialType),
		.Eyelashes = UE::MetaHuman::CreateMaterialInstance(BaseEyelashesMaterialLOD0, InPreviewMaterialType),
		.EyelashesHiLods = UE::MetaHuman::CreateMaterialInstance(BaseEyelashesMaterialHiLODs, InPreviewMaterialType),
	};
}

UMaterialInstanceDynamic* FMetaHumanCharacterSkinMaterials::GetBodyPreviewMaterialInstance(EMetaHumanCharacterSkinPreviewMaterial InPreviewMaterialType)
{
	UMaterialInterface* BaseBodyMaterial = nullptr;

	switch (InPreviewMaterialType)
	{
		case EMetaHumanCharacterSkinPreviewMaterial::Default:
			BaseBodyMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.Material'/" UE_PLUGIN_NAME "/Materials/M_GrayTexture_Body.M_GrayTexture_Body'"));
			break;

		case EMetaHumanCharacterSkinPreviewMaterial::Editable:
		case EMetaHumanCharacterSkinPreviewMaterial::Clay:
			BaseBodyMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Script/Engine.MaterialInstanceConstant'/" UE_PLUGIN_NAME "/Materials/MI_Skin_Body_MHC.MI_Skin_Body_MHC'"));
			break;

		default:
			break;
	};

	check(BaseBodyMaterial);
	return UE::MetaHuman::CreateMaterialInstance(BaseBodyMaterial, InPreviewMaterialType);
}

UMaterialInstanceConstant* FMetaHumanCharacterSkinMaterials::CreateMaterialInstanceCopy(TNotNull<UMaterialInstance*> InMaterialInstance, TNotNull<UObject*> InOuter)
{
	check(InMaterialInstance->Parent);

	constexpr FStringView PrefixMID = TEXTVIEW("MID_");
	constexpr FStringView PrefixMIC = TEXTVIEW("MIC_");

	// TODO: Generate a unique name if this check fails
	check(InMaterialInstance->GetName().StartsWith(PrefixMID, ESearchCase::CaseSensitive));

	const FString MaterialConstantName = PrefixMIC + InMaterialInstance->GetName().RightChop(PrefixMID.Len());
	UMaterialInstanceConstant* MaterialInstanceConstant = NewObject<UMaterialInstanceConstant>(InOuter, FName{ MaterialConstantName });
	MaterialInstanceConstant->SetParentEditorOnly(InMaterialInstance->Parent);

	// MaterialInstanceConstant->CopyMaterialUniformParametersEditorOnly(InMaterialInstance);

	// Ideally we would use CopyMaterialUniformParametersEditorOnly, however, that function will override the parameters even if they are are the same.
	// This breaks the chain of material parameters for the LOD materials so we use a custom function to only copy parameters when they are actually different
	// from the material we are copying from
	auto CopyMaterialParametersIfNeeded = [](EMaterialParameterType ParamType, UMaterialInstance* SourceMaterial, UMaterialInstanceConstant* TargetMaterial)
		{
			if (SourceMaterial && TargetMaterial)
			{
				TMap<FMaterialParameterInfo, FMaterialParameterMetadata> SourceParams;
				SourceMaterial->GetAllParametersOfType(ParamType, SourceParams);

				TMap<FMaterialParameterInfo, FMaterialParameterMetadata> TargetParams;
				TargetMaterial->GetAllParametersOfType(ParamType, TargetParams);

				for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& SourceParamPair : SourceParams)
				{
					const FMaterialParameterInfo& SourceParamInfo = SourceParamPair.Key;
					const FMaterialParameterMetadata& SourceParam = SourceParamPair.Value;

					check(TargetParams.Contains(SourceParamInfo));
					const FMaterialParameterMetadata& TargetParam = TargetParams[SourceParamInfo];

					if (SourceParam.Value != TargetParam.Value)
					{
						switch (ParamType)
						{
							case EMaterialParameterType::Scalar:
								TargetMaterial->SetScalarParameterValueEditorOnly(SourceParamInfo, SourceParam.Value.AsScalar());
								break;

							case EMaterialParameterType::Vector:
								TargetMaterial->SetVectorParameterValueEditorOnly(SourceParamInfo, SourceParam.Value.AsLinearColor());
								break;

							case EMaterialParameterType::Texture:
								TargetMaterial->SetTextureParameterValueEditorOnly(SourceParamInfo, SourceParam.Value.Texture);
								break;

							case EMaterialParameterType::StaticSwitch:
								TargetMaterial->SetStaticSwitchParameterValueEditorOnly(SourceParamInfo, SourceParam.Value.AsStaticSwitch());
								break;

							default:
								break;
						}
					}
				}
			}
		};

	CopyMaterialParametersIfNeeded(EMaterialParameterType::Scalar, InMaterialInstance, MaterialInstanceConstant);
	CopyMaterialParametersIfNeeded(EMaterialParameterType::Vector, InMaterialInstance, MaterialInstanceConstant);
	CopyMaterialParametersIfNeeded(EMaterialParameterType::Texture, InMaterialInstance, MaterialInstanceConstant);
	CopyMaterialParametersIfNeeded(EMaterialParameterType::StaticSwitch, InMaterialInstance, MaterialInstanceConstant);

	MaterialInstanceConstant->PostEditChange();

	return MaterialInstanceConstant;
}

void FMetaHumanCharacterSkinMaterials::SetMaterialInstanceParent(TNotNull<UMaterialInstanceConstant*> InMaterial, TNotNull<UMaterialInterface*> InNewParent)
{
	// Save the static switches of the material so they can be reset after the material
	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> StaticSwitches;
	InMaterial->GetAllParametersOfType(EMaterialParameterType::StaticSwitch, StaticSwitches);

	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> ScalarParams;
	InMaterial->GetAllParametersOfType(EMaterialParameterType::Scalar, ScalarParams);

	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> ParentStaticSwitches;
	InMaterial->GetAllParametersOfType(EMaterialParameterType::StaticSwitch, ParentStaticSwitches);

	InMaterial->SetParentEditorOnly(InNewParent);

	// Reapply all static switches
	for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& StaticSwitchPair : StaticSwitches)
	{
		const FMaterialParameterInfo& Info = StaticSwitchPair.Key;
		const FMaterialParameterMetadata& Param = StaticSwitchPair.Value;
		const FMaterialParameterMetadata& ParentParam = ParentStaticSwitches[Info];

		const bool bIsEnabled = Param.Value.AsStaticSwitch();
		const bool bIsParentEnabled = ParentParam.Value.AsStaticSwitch();

		if (bIsEnabled != bIsParentEnabled)
		{
			InMaterial->SetStaticSwitchParameterValueEditorOnly(Info, bIsEnabled);
		}
	}

	// Need to be called after SetParentEditorOnly
	InMaterial->PostEditChange();
}

#undef LOCTEXT_NAMESPACE