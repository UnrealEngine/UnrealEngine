// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterSkin.h"

#include "Engine/Texture2D.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanCharacterSkin)

namespace UE::MetaHuman
{
	template<typename TEnum>
	static TMap<TEnum, TObjectPtr<UTexture2D>> LoadTextures(const TMap<TEnum, TSoftObjectPtr<UTexture2D>>& InSoftTextures)
	{
		TMap<TEnum, TObjectPtr<UTexture2D>> LoadedTextures;
		for (const TPair<TEnum, TSoftObjectPtr<UTexture2D>>& SoftTexturePair : InSoftTextures)
		{
			const TEnum TextureType = SoftTexturePair.Key;
			const TSoftObjectPtr<UTexture2D> Texture = SoftTexturePair.Value;

			if (!Texture.IsNull())
			{
				LoadedTextures.Add(TextureType, Texture.LoadSynchronous());
			}
		}
		return LoadedTextures;
	}
}

void FMetaHumanCharacterSkinTextureSet::Append(const FMetaHumanCharacterSkinTextureSet& InOther)
{
	Face.Append(InOther.Face);
	Body.Append(InOther.Body);
}

FMetaHumanCharacterSkinTextureSet FMetaHumanCharacterSkinTextureSoftSet::LoadTextureSet() const
{
	return FMetaHumanCharacterSkinTextureSet
	{
		.Face = UE::MetaHuman::LoadTextures(Face),
		.Body = UE::MetaHuman::LoadTextures(Body)
	};
}

FMetaHumanCharacterSkinTextureSet FMetaHumanCharacterSkinSettings::GetFinalSkinTextureSet(const FMetaHumanCharacterSkinTextureSet& InSkinTextureSet) const
{
	FMetaHumanCharacterSkinTextureSet FinalSkinTextureSet = InSkinTextureSet;

	if (bEnableTextureOverrides)
	{
		FMetaHumanCharacterSkinTextureSet LoadedOverrides = TextureOverrides.LoadTextureSet();

		FinalSkinTextureSet.Append(LoadedOverrides);
	}

	return FinalSkinTextureSet;
}