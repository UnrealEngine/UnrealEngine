// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"

#include "Algo/Find.h"
#include "Algo/Transform.h"
#include "Containers/Set.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditTextureSelectionMappings)

TArray<FName> UCharacterMaterialEditTextureSelectionMappings::GetMappedProperties() const
{
	TSet<FName> Properties;
	Algo::Transform(Mappings, Properties, &FCharacterMaterialEditTextureSelectionMapping::PropertyName);
	Properties.Remove(NAME_None);
	return Properties.Array();
}

void UCharacterMaterialEditTextureSelectionMappings::Apply(const FCharacterMaterialEditApplyContext& InContext) const
{
	for (const FCharacterMaterialEditTextureSelectionMapping& Mapping : Mappings)
	{
		uint8 SelectedValue = 0;
		if (!InContext.TryReadByte(Mapping.PropertyName, SelectedValue))
		{
			continue;
		}

		const FCharacterMaterialTextureSelection* Selection =
			Algo::FindBy(Mapping.TextureSelections, SelectedValue, &FCharacterMaterialTextureSelection::PropertyValue);

		if (!Selection)
		{
			continue;
		}

		const int32 NumParameters = FMath::Min(Mapping.MaterialParameterNames.Num(), Selection->MaterialParameterValues.Num());

		TArray<TStrongObjectPtr<UTexture2D>> Textures;
		Textures.Reserve(NumParameters);

		Algo::Transform(MakeArrayView(Selection->MaterialParameterValues.GetData(), NumParameters),
						Textures,
						[](const TSoftObjectPtr<UTexture2D>& InTexture)
						{
							return TStrongObjectPtr<UTexture2D>{ InTexture.LoadSynchronous() };
						});

		for (const FCharacterMaterialMeshSlot& Slot : Mapping.TargetMaterialSlots)
		{
			UMaterialInstanceDynamic* Material = InContext.ResolveSlotMaterial(Slot);
			if (!IsValid(Material))
			{
				continue;
			}

			for (int32 ParameterIndex = 0; ParameterIndex < NumParameters; ++ParameterIndex)
			{
				Material->SetTextureParameterValue(Mapping.MaterialParameterNames[ParameterIndex], Textures[ParameterIndex].Get());
			}
		}
	}
}
