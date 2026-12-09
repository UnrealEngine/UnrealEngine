// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"

#include "Algo/Find.h"
#include "Containers/Set.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditTextureSelectionMappings)

namespace
{
	void ApplyTexture(TNotNull<UMaterialInstanceDynamic*> Material, FName ParameterName, UTexture* Texture)
	{
		if (!Texture && Material->Parent)
		{
			// Null does not clear a MID override; explicitly restore its parent's effective texture instead.
			Material->Parent->GetTextureParameterValue(ParameterName, Texture);
		}
		if (!Texture && GEngine)
		{
			Texture = GEngine->DefaultTexture;
		}
		if (Texture)
		{
			Material->SetTextureParameterValue(ParameterName, Texture);
		}
	}
}

TArray<FName> UCharacterMaterialEditTextureSelectionMappings::GetMappedProperties() const
{
	TSet<FName> Properties;
	for (const FCharacterMaterialEditTextureSelectionMapping& Mapping : Mappings)
	{
		Properties.Add(Mapping.PropertyName);
	}
	Properties.Remove(NAME_None);
	return Properties.Array();
}

void UCharacterMaterialEditTextureSelectionMappings::GetWrittenParameters(TArray<FCharacterMaterialEditParameterTarget>& OutTargets) const
{
	for (const FCharacterMaterialEditTextureSelectionMapping& Mapping : Mappings)
	{
		for (const FCharacterMaterialMeshSlot& Slot : Mapping.TargetMaterialSlots)
		{
			for (const FName ParameterName : Mapping.MaterialParameterNames)
			{
				OutTargets.AddUnique({ Slot, ParameterName });
			}
		}

		// A binding's slot index addresses TargetMaterialSlots; INDEX_NONE addresses all of them.
		for (const FCharacterMaterialCustomTextureBinding& Binding : Mapping.CustomTextureBindings)
		{
			for (int32 SlotIndex = 0; SlotIndex < Mapping.TargetMaterialSlots.Num(); ++SlotIndex)
			{
				if (Binding.TargetMaterialSlotIndex != INDEX_NONE && Binding.TargetMaterialSlotIndex != SlotIndex)
				{
					continue;
				}

				OutTargets.AddUnique({ Mapping.TargetMaterialSlots[SlotIndex], Binding.MaterialParameter });
				if (!Binding.CustomTextureSwitchParameter.IsNone())
				{
					OutTargets.AddUnique({ Mapping.TargetMaterialSlots[SlotIndex], Binding.CustomTextureSwitchParameter });
				}
			}
		}
	}
}

void UCharacterMaterialEditTextureSelectionMappings::Apply(const FCharacterMaterialEditApplyContext& InContext) const
{
	for (const FCharacterMaterialEditTextureSelectionMapping& Mapping : Mappings)
	{
		const FCharacterMaterialEditTextureSelectionState* SelectionState = nullptr;
		if (!InContext.TryReadTextureSelectionState(Mapping.PropertyName, SelectionState))
		{
			continue;
		}

		const bool bUseCustomTextures = SelectionState->bAllowCustomTextures && SelectionState->bUseCustomTextures;
		for (const FCharacterMaterialCustomTextureBinding& Binding : Mapping.CustomTextureBindings)
		{
			TConstArrayView<FCharacterMaterialMeshSlot> TargetSlots = Mapping.TargetMaterialSlots;
			if (Binding.TargetMaterialSlotIndex != INDEX_NONE)
			{
				if (!Mapping.TargetMaterialSlots.IsValidIndex(Binding.TargetMaterialSlotIndex))
				{
					continue;
				}
				TargetSlots = TargetSlots.Slice(Binding.TargetMaterialSlotIndex, 1);
			}

			for (const FCharacterMaterialMeshSlot& BindingSlot : TargetSlots)
			{
				UMaterialInstanceDynamic* Material = InContext.ResolveSlotMaterial(BindingSlot);
				if (!IsValid(Material))
				{
					continue;
				}
				const bool bCanWriteSwitch = !Binding.CustomTextureSwitchParameter.IsNone()
					&& InContext.CanWriteParameter(BindingSlot, Binding.CustomTextureSwitchParameter);
				if (bCanWriteSwitch)
				{
					// Reset the switch even when there is no matching preset to restore below.
					Material->SetScalarParameterValue(Binding.CustomTextureSwitchParameter, bUseCustomTextures ? 1.0f : 0.0f);
				}
				const bool bCanWriteTexture = !Binding.MaterialParameter.IsNone()
					&& InContext.CanWriteParameter(BindingSlot, Binding.MaterialParameter);
				if (bCanWriteTexture)
				{
					const FCharacterMaterialEditCustomTexture* CustomTexture = bUseCustomTextures
						? Algo::FindBy(SelectionState->CustomTextures, Binding.TextureName, &FCharacterMaterialEditCustomTexture::TextureName)
						: nullptr;
					const TStrongObjectPtr<UTexture> Texture(CustomTexture ? CustomTexture->DefaultTexture.LoadSynchronous() : nullptr);
					// Restore binding-only parameters when custom mode is off; preset writes below take precedence.
					ApplyTexture(Material, Binding.MaterialParameter, Texture.Get());
				}
			}
		}
		if (bUseCustomTextures)
		{
			// Reused preview MIDs must not retain preset textures that fresh pipeline MIDs would inherit.
			for (int32 SlotIndex = 0; SlotIndex < Mapping.TargetMaterialSlots.Num(); ++SlotIndex)
			{
				const FCharacterMaterialMeshSlot& Slot = Mapping.TargetMaterialSlots[SlotIndex];
				UMaterialInstanceDynamic* Material = InContext.ResolveSlotMaterial(Slot);
				if (!IsValid(Material))
				{
					continue;
				}

				for (const FName ParameterName : Mapping.MaterialParameterNames)
				{
					if (ParameterName.IsNone() || !InContext.CanWriteParameter(Slot, ParameterName))
					{
						continue;
					}

					const bool bHasCustomBinding = Mapping.CustomTextureBindings.ContainsByPredicate(
						[ParameterName, SlotIndex](const FCharacterMaterialCustomTextureBinding& Binding)
						{
							const bool bTargetsSlot = Binding.TargetMaterialSlotIndex == INDEX_NONE
								|| Binding.TargetMaterialSlotIndex == SlotIndex;
							return bTargetsSlot && Binding.MaterialParameter == ParameterName;
						});
					if (!bHasCustomBinding)
					{
						ApplyTexture(Material, ParameterName, nullptr);
					}
				}
			}
			continue;
		}

		const FCharacterMaterialTextureSelection* Selection =
			Algo::FindBy(Mapping.TextureSelections, SelectionState->Selection, &FCharacterMaterialTextureSelection::PropertyValue);
		if (!Selection)
		{
			continue;
		}

		const int32 NumParameters = FMath::Min(Mapping.MaterialParameterNames.Num(), Selection->MaterialParameterValues.Num());
		TArray<TStrongObjectPtr<UTexture>> Textures;
		Textures.Reserve(NumParameters);
		for (int32 ParameterIndex = 0; ParameterIndex < NumParameters; ++ParameterIndex)
		{
			Textures.Emplace(Selection->MaterialParameterValues[ParameterIndex].LoadSynchronous());
		}

		for (const FCharacterMaterialMeshSlot& Slot : Mapping.TargetMaterialSlots)
		{
			UMaterialInstanceDynamic* Material = InContext.ResolveSlotMaterial(Slot);
			if (!IsValid(Material))
			{
				continue;
			}

			for (int32 ParameterIndex = 0; ParameterIndex < Textures.Num(); ++ParameterIndex)
			{
				const FName ParameterName = Mapping.MaterialParameterNames[ParameterIndex];
				if (InContext.CanWriteParameter(Slot, ParameterName))
				{
					ApplyTexture(Material, ParameterName, Textures[ParameterIndex].Get());
				}
			}
		}
	}
}
