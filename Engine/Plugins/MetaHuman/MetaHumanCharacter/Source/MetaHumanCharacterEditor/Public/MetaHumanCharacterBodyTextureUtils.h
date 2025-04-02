// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacter.h"

class FMetaHumanFaceTextureSynthesizer;
class UMaterialInstanceDynamic;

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
