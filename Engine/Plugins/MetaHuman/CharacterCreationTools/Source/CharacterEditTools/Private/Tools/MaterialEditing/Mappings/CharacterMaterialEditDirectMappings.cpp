// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditDirectMappings.h"

// Core
#include "Algo/Transform.h"
#include "Containers/Set.h"
#include "Math/Color.h"

// Engine
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditDirectMappings)

TArray<FName> UCharacterMaterialEditDirectMappings::GetMappedProperties() const
{
	TSet<FName> Properties;
	Algo::Transform(DirectMappings, Properties, &FCharacterMaterialEditDirectMapping::PropertyName);
	Properties.Remove(NAME_None);
	return Properties.Array();
}

void UCharacterMaterialEditDirectMappings::GetWrittenParameters(TArray<FCharacterMaterialEditParameterTarget>& OutTargets) const
{
	for (const FCharacterMaterialEditDirectMapping& Mapping : DirectMappings)
	{
		for (const FCharacterMaterialMeshSlot& Slot : Mapping.TargetMaterialSlots)
		{
			OutTargets.AddUnique({ Slot, Mapping.MaterialParameter });
		}
	}
}

void UCharacterMaterialEditDirectMappings::Apply(const FCharacterMaterialEditApplyContext& InContext) const
{
	// Each entry reads its source value once, then fans it out across every targeted slot's MID.
	for (const FCharacterMaterialEditDirectMapping& Mapping : DirectMappings)
	{
		switch (Mapping.ParameterType)
		{
		case ECharacterMaterialEditParameterType::Toggle:
		case ECharacterMaterialEditParameterType::Scalar:
		{
			float ScalarValue = 0.0f;
			if (InContext.TryReadScalar(Mapping.PropertyName, ScalarValue))
			{
				for (const FCharacterMaterialMeshSlot& Slot : Mapping.TargetMaterialSlots)
				{
					if (UMaterialInstanceDynamic* Material = InContext.ResolveSlotMaterial(Slot); IsValid(Material) && InContext.CanWriteParameter(Slot, Mapping.MaterialParameter))
					{
						Material->SetScalarParameterValue(Mapping.MaterialParameter, ScalarValue);
					}
				}
			}
			break;
		}

		case ECharacterMaterialEditParameterType::Vector:
		{
			FLinearColor ColorValue = FLinearColor::Black;
			if (InContext.TryReadColor(Mapping.PropertyName, ColorValue))
			{
				for (const FCharacterMaterialMeshSlot& Slot : Mapping.TargetMaterialSlots)
				{
					if (UMaterialInstanceDynamic* Material = InContext.ResolveSlotMaterial(Slot); IsValid(Material) && InContext.CanWriteParameter(Slot, Mapping.MaterialParameter))
					{
						Material->SetVectorParameterValue(Mapping.MaterialParameter, ColorValue);
					}
				}
			}
			break;
		}

		case ECharacterMaterialEditParameterType::Texture:
		{
			UTexture* TextureValue = nullptr;
			if (InContext.TryReadTexture(Mapping.PropertyName, TextureValue))
			{
				for (const FCharacterMaterialMeshSlot& Slot : Mapping.TargetMaterialSlots)
				{
					if (UMaterialInstanceDynamic* Material = InContext.ResolveSlotMaterial(Slot); IsValid(Material) && InContext.CanWriteParameter(Slot, Mapping.MaterialParameter))
					{
						Material->SetTextureParameterValue(Mapping.MaterialParameter, TextureValue);
					}
				}
			}
			break;
		}

		default:
			checkNoEntry();
		}
	}
}
