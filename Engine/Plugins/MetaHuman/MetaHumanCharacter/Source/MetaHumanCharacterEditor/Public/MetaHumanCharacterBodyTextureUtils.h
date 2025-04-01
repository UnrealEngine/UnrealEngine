// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacter.h"

#include "MetaHumanCharacterBodyTextureUtils.generated.h"

class FMetaHumanFaceTextureSynthesizer;
class UMaterialInstanceDynamic;

UENUM()
enum class EBodyTextureSize : uint8
{
	Size_1K = 0	UMETA(DisplayName="1K"),
	Size_2K		UMETA(DisplayName="2K"),
	Size_4K		UMETA(DisplayName="4K"),
	Size_8K		UMETA(DisplayName="8K"),

	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EBodyTextureSize, EBodyTextureSize::Count);


// Helper class providing stateless static functions for managing body textures
class FMetaHumanCharacterBodyTextureUtils
{
public:
	/**
	 * Utilities to get the default chest and body textures
	 */
	METAHUMANCHARACTEREDITOR_API static TMap<EChestTextureType, TObjectPtr<class UTexture2D>> GetChestTextures(const FMetaHumanCharacterSkinProperties& InSkinProperties);
	METAHUMANCHARACTEREDITOR_API static TMap<EBodyTextureType, TObjectPtr<class UTexture2D>> GetBodyTextures(const FMetaHumanCharacterSkinProperties& InSkinProperties);

	/**
	 * Get the skin tone and update the body material with rgb bias parameters and textures. Updates the rgb bias and textures for the chest in the face material to match
	 */
	static void GetSkinToneAndUpdateMaterials(const FMetaHumanCharacterSkinProperties& InSkinProperties,
											  const FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer,
											  const FMetaHumanCharacterSkinTextureSet& InFinalSkinTextureSet,
											  const struct FMetaHumanCharacterFaceMaterialSet& InFaceMaterialSet,
											  TNotNull<UMaterialInstanceDynamic*> InBodyMID);
};
