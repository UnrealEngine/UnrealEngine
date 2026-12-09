// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditUVMappings.h"

#include "Algo/Transform.h"
#include "Containers/Set.h"
#include "Materials/MaterialInstanceDynamic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditUVMappings)

TArray<FName> UCharacterMaterialEditUVMappings::GetMappedProperties() const
{
	TSet<FName> Properties;
	Algo::Transform(Mappings, Properties, &FCharacterMaterialEditUVMapping::PropertyU);
	Algo::Transform(Mappings, Properties, &FCharacterMaterialEditUVMapping::PropertyV);
	Properties.Remove(NAME_None);
	return Properties.Array();
}

void UCharacterMaterialEditUVMappings::GetWrittenParameters(TArray<FCharacterMaterialEditParameterTarget>& OutTargets) const
{
	for (const FCharacterMaterialEditUVMapping& Mapping : Mappings)
	{
		for (const FCharacterMaterialMeshSlot& Slot : Mapping.TargetMaterialSlots)
		{
			OutTargets.AddUnique({ Slot, Mapping.ParameterU });
			OutTargets.AddUnique({ Slot, Mapping.ParameterV });
		}
	}
}

void UCharacterMaterialEditUVMappings::Apply(const FCharacterMaterialEditApplyContext& InContext) const
{
	// Each entry reads its U/V properties once and writes them onto every targeted slot's MID.
	// ColorPickerTexture is UI-only and intentionally not written.
	for (const FCharacterMaterialEditUVMapping& Mapping : Mappings)
	{
		float UValue = 0.0f;
		const bool bHasU = InContext.TryReadScalar(Mapping.PropertyU, UValue);

		float VValue = 0.0f;
		const bool bHasV = InContext.TryReadScalar(Mapping.PropertyV, VValue);

		if (!bHasU && !bHasV)
		{
			continue;
		}

		for (const FCharacterMaterialMeshSlot& Slot : Mapping.TargetMaterialSlots)
		{
			UMaterialInstanceDynamic* Material = InContext.ResolveSlotMaterial(Slot);
			if (!IsValid(Material))
			{
				continue;
			}

			if (bHasU && InContext.CanWriteParameter(Slot, Mapping.ParameterU))
			{
				Material->SetScalarParameterValue(Mapping.ParameterU, UValue);
			}
			if (bHasV && InContext.CanWriteParameter(Slot, Mapping.ParameterV))
			{
				Material->SetScalarParameterValue(Mapping.ParameterV, VValue);
			}
		}
	}
}
