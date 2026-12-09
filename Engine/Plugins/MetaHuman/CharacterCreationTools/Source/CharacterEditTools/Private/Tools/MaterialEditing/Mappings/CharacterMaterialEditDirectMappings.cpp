// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditDirectMappings.h"

// Core
#include "Algo/Transform.h"
#include "Containers/Set.h"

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
	for (const FCharacterMaterialEditDirectMapping& Mapping : DirectMappings)
	{
		ApplyToSlots(InContext, Mapping.PropertyName, Mapping.ParameterType, Mapping.TargetMaterialSlots, Mapping.MaterialParameter);
	}
}
