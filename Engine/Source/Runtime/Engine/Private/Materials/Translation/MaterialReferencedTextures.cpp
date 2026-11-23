// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/MaterialReferencedTextures.h"

#include "Engine/TextureCollection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialReferencedTextures)

#if WITH_EDITORONLY_DATA

int32 FMaterialReferencedTextures::FindOrAddTexture(UObject* InTexture)
{
	if (!InTexture)
	{
		return INDEX_NONE;
	}
	return Textures.AddUnique(InTexture);
}

int32 FMaterialReferencedTextures::FindOrAddTextureCollection(UTextureCollection* InTextureCollection)
{
	if (!InTextureCollection)
	{
		return INDEX_NONE;
	}
	return TextureCollections.AddUnique(InTextureCollection);
}

#endif // WITH_EDITORONLY_DATA
