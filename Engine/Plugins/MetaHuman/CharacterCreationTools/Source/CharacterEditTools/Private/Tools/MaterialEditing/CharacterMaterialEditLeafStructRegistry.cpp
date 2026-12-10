// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MaterialEditing/CharacterMaterialEditLeafStructRegistry.h"

#include "Algo/Find.h"
#include "Math/Color.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "UObject/Class.h"

namespace
{
	/** Custom texture entries are named by the config: drop the names it no longer has and add the ones it gained. */
	bool ReconcileTextureSelectionState(FStructView InOutValue, FConstStructView InDefaults)
	{
		FCharacterMaterialEditTextureSelectionState& State = InOutValue.Get<FCharacterMaterialEditTextureSelectionState>();
		const FCharacterMaterialEditTextureSelectionState& Defaults = InDefaults.Get<FCharacterMaterialEditTextureSelectionState>();
		const int32 NumRemoved = State.CustomTextures.RemoveAll([&Defaults](const FCharacterMaterialEditCustomTexture& Texture)
		{
			return Texture.TextureName.IsNone()
				|| !Algo::FindBy(Defaults.CustomTextures, Texture.TextureName, &FCharacterMaterialEditCustomTexture::TextureName);
		});
		bool bChanged = NumRemoved > 0;

		for (const FCharacterMaterialEditCustomTexture& DefaultTexture : Defaults.CustomTextures)
		{
			if (!DefaultTexture.TextureName.IsNone()
				&& !Algo::FindBy(State.CustomTextures, DefaultTexture.TextureName, &FCharacterMaterialEditCustomTexture::TextureName))
			{
				State.CustomTextures.Add(DefaultTexture);
				bChanged = true;
			}
		}
		return bChanged;
	}
}

FCharacterMaterialEditLeafStructRegistry::FCharacterMaterialEditLeafStructRegistry()
{
	// Seeded here rather than by a module so that every user of the bag sees the built-in types, whatever the
	// module load order.
	Register(TBaseStructure<FLinearColor>::Get());

	FCharacterMaterialEditLeafStruct TextureSelectionState;
	// Selection states have their own mapping kind; neither the state nor its members are direct sources.
	TextureSelectionState.bDirectSource = false;
	TextureSelectionState.Reconcile = &ReconcileTextureSelectionState;
	Register(FCharacterMaterialEditTextureSelectionState::StaticStruct(), MoveTemp(TextureSelectionState));
}

FCharacterMaterialEditLeafStructRegistry& FCharacterMaterialEditLeafStructRegistry::Get()
{
	static FCharacterMaterialEditLeafStructRegistry Registry;
	return Registry;
}

void FCharacterMaterialEditLeafStructRegistry::Register(TNotNull<const UScriptStruct*> InStruct, FCharacterMaterialEditLeafStruct InLeafStruct)
{
	LeafStructs.Add(InStruct, MoveTemp(InLeafStruct));
}

void FCharacterMaterialEditLeafStructRegistry::Unregister(TNotNull<const UScriptStruct*> InStruct)
{
	LeafStructs.Remove(InStruct);
}

const FCharacterMaterialEditLeafStruct* FCharacterMaterialEditLeafStructRegistry::Find(const UScriptStruct* InStruct) const
{
	return InStruct ? LeafStructs.Find(InStruct) : nullptr;
}

void FCharacterMaterialEditLeafStructRegistry::ForEachLeafStruct(TFunctionRef<void(const UScriptStruct*, const FCharacterMaterialEditLeafStruct&)> InFunction) const
{
	for (const TPair<const UScriptStruct*, FCharacterMaterialEditLeafStruct>& Pair : LeafStructs)
	{
		InFunction(Pair.Key, Pair.Value);
	}
}
