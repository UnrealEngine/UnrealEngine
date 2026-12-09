// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditCustomizationUtils.h"

// Engine
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"

// PropertyEditor
#include "PropertyHandle.h"

namespace UE::Character::Private
{
	FText GetNoneText()
	{
		return NSLOCTEXT("MetaHumanMaterialEditCustomization", "NoneValue", "None");
	}

	FText GetNameValueText(const TSharedPtr<IPropertyHandle>& InHandle)
	{
		FName CurrentValue;
		if (InHandle.IsValid())
		{
			InHandle->GetValue(CurrentValue);
		}
		return CurrentValue.IsNone() ? GetNoneText() : FText::FromName(CurrentValue);
	}

	TArray<FName> ResolveSlotMaterialParameterNames(
		TNotNull<const UCharacterMaterialEditConfigSet*> InConfigSet,
		TConstArrayView<FCharacterMaterialMeshSlot> InSlots,
		ECharacterMaterialEditParameterType InParameterType)
	{
		TArray<FName> ParameterNames;

		for (const FCharacterMaterialMeshSlot& Slot : InSlots)
		{
			const FCharacterMaterialReferenceMesh* ReferenceMesh = InConfigSet->ReferenceMeshes.Find(Slot.MeshName);
			if (!ReferenceMesh)
			{
				continue;
			}

			const TSoftObjectPtr<UMaterialInterface>* FoundMaterial = ReferenceMesh->SlotMaterials.Find(Slot.MaterialSlotName);
			if (!FoundMaterial)
			{
				continue;
			}

			const UMaterialInterface* MaterialInterface = FoundMaterial->LoadSynchronous();
			if (!MaterialInterface)
			{
				continue;
			}

			// Only the parameter kind this mapping writes (Toggle is written as a scalar).
			TArray<FMaterialParameterInfo> ParameterInfos;
			TArray<FGuid> ParameterIds;
			switch (InParameterType)
			{
			case ECharacterMaterialEditParameterType::Toggle:
			case ECharacterMaterialEditParameterType::Scalar:
				MaterialInterface->GetAllScalarParameterInfo(ParameterInfos, ParameterIds);
				break;

			case ECharacterMaterialEditParameterType::Vector:
				MaterialInterface->GetAllVectorParameterInfo(ParameterInfos, ParameterIds);
				break;

			case ECharacterMaterialEditParameterType::Texture:
				MaterialInterface->GetAllTextureParameterInfo(ParameterInfos, ParameterIds);
				break;

			default:
				break;
			}

			for (const FMaterialParameterInfo& ParameterInfo : ParameterInfos)
			{
				ParameterNames.AddUnique(ParameterInfo.Name);
			}
		}

		return ParameterNames;
	}
}
