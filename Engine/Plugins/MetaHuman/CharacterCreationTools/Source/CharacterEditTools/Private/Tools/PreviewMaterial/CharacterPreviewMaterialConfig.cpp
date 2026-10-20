// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/PreviewMaterial/CharacterPreviewMaterialConfig.h"

// Core
#include "Algo/Transform.h"

// Engine
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterPreviewMaterialConfig)

namespace
{
/** Slot names of a reference mesh; loads the mesh, so it is for editor comboboxes only. */
TArray<FName> GetReferenceMeshSlotNames(const UCharacterPreviewMaterialsConfig& InConfig, FName InMeshName)
{
	TArray<FName> MaterialSlots;

	if (const TSoftObjectPtr<USkeletalMesh>* FoundMesh = InConfig.ReferenceMeshes.Find(InMeshName))
	{
		if (const USkeletalMesh* ReferenceMesh = FoundMesh->LoadSynchronous())
		{
			const TArray<FSkeletalMaterial>& Materials = ReferenceMesh->GetMaterials();
			MaterialSlots.Reserve(Materials.Num());

			Algo::Transform(Materials, MaterialSlots, &FSkeletalMaterial::MaterialSlotName);
		}
	}

	return MaterialSlots;
}
}

TArray<FName> UCharacterPreviewMaterialSet::GetReferenceMeshNames() const
{
	TArray<FName> MeshNames;

	if (UCharacterPreviewMaterialsConfig* Outer = GetTypedOuter<UCharacterPreviewMaterialsConfig>())
	{
		MeshNames.Reserve(Outer->ReferenceMeshes.Num());
		Algo::Transform(Outer->ReferenceMeshes, MeshNames, &TPair<FName, TSoftObjectPtr<USkeletalMesh>>::Key);
	}

	return MeshNames;
}

TArray<FName> UCharacterPreviewMaterialSet::GetMeshMaterialSlots() const
{
	if (const UCharacterPreviewMaterialsConfig* Outer = GetTypedOuter<UCharacterPreviewMaterialsConfig>())
	{
		return GetReferenceMeshSlotNames(*Outer, MeshName);
	}

	return TArray<FName>();
}

TArray<FName> UCharacterMaterialEditOverrideConfig::GetMaterialSlotOptions() const
{
	const UCharacterPreviewMaterialsConfig* Outer = GetTypedOuter<UCharacterPreviewMaterialsConfig>();
	if (!Outer)
	{
		return TArray<FName>();
	}

	// The mesh is the key this config is stored under, so find it by identity.
	for (const TPair<FName, TObjectPtr<UCharacterMaterialEditOverrideConfig>>& OverridePair : Outer->MaterialOverrides)
	{
		if (OverridePair.Value == this)
		{
			return GetReferenceMeshSlotNames(*Outer, OverridePair.Key);
		}
	}

	return TArray<FName>();
}

#if WITH_EDITOR
void UCharacterPreviewMaterialConfig::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// A new array element starts with no object. There is only one class to pick, so create it.
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UCharacterPreviewMaterialConfig, MaterialSets))
	{
		for (TObjectPtr<UCharacterPreviewMaterialSet>& MaterialSet : MaterialSets)
		{
			if (!MaterialSet)
			{
				MaterialSet = NewObject<UCharacterPreviewMaterialSet>(this, NAME_None, RF_Transactional);
			}
		}
	}
}
#endif

const UCharacterPreviewMaterialConfig* UCharacterPreviewMaterialsConfig::FindConfig(FName InName) const
{
	const TObjectPtr<UCharacterPreviewMaterialConfig>* FoundConfig = Configs.Find(InName);
	return FoundConfig ? *FoundConfig : nullptr;
}

#if WITH_EDITOR
void UCharacterPreviewMaterialsConfig::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// A new map entry starts with no object. There is only one class to pick, so create it.
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UCharacterPreviewMaterialsConfig, MaterialOverrides))
	{
		for (TPair<FName, TObjectPtr<UCharacterMaterialEditOverrideConfig>>& OverridePair : MaterialOverrides)
		{
			if (!OverridePair.Value)
			{
				OverridePair.Value = NewObject<UCharacterMaterialEditOverrideConfig>(this, NAME_None, RF_Transactional);
			}
		}
	}
}
#endif

TArray<FName> UCharacterMaterialEditOverrideConfig::GetAppearanceOptions() const
{
	TArray<FName> AppearanceNames;

	if (const UCharacterPreviewMaterialsConfig* Outer = GetTypedOuter<UCharacterPreviewMaterialsConfig>())
	{
		Outer->Configs.GenerateKeyArray(AppearanceNames);
	}

	return AppearanceNames;
}

TArray<FName> UCharacterMaterialEditOverrideConfig::GetMaterialParameterOptions() const
{
	TArray<FName> ParameterNames;

#if WITH_EDITORONLY_DATA
	const TArray<EMaterialParameterType> ParameterTypes = { EMaterialParameterType::Scalar, EMaterialParameterType::Vector, EMaterialParameterType::Texture };
	for (const FCharacterMaterialEditOverride& Override : Overrides)
	{
		const UMaterialInterface* ReferenceMaterial = Override.ReferenceMaterial.LoadSynchronous();
		if (!ReferenceMaterial)
		{
			continue;
		}

		for (const EMaterialParameterType ParameterType : ParameterTypes)
		{
			TArray<FMaterialParameterInfo> ParameterInfos;
			TArray<FGuid> ParameterIds;
			ReferenceMaterial->GetAllParameterInfoOfType(ParameterType, ParameterInfos, ParameterIds);
			for (const FMaterialParameterInfo& ParameterInfo : ParameterInfos)
			{
				ParameterNames.AddUnique(ParameterInfo.Name);
			}
		}
	}

	ParameterNames.Sort(FNameLexicalLess());
#endif

	return ParameterNames;
}

TArray<FName> UCharacterPreviewMaterialsConfig::GetReferenceMeshNames() const
{
	TArray<FName> MeshNames;
	MeshNames.Reserve(ReferenceMeshes.Num());
	Algo::Transform(ReferenceMeshes, MeshNames, &TPair<FName, TSoftObjectPtr<USkeletalMesh>>::Key);
	return MeshNames;
}

TArray<FName> UCharacterPreviewMaterialsConfig::GetAppearanceNames() const
{
	TArray<FName> AppearanceNames;
	AppearanceNames.Reserve(Configs.Num());
	Algo::Transform(Configs, AppearanceNames, &TPair<FName, TObjectPtr<UCharacterPreviewMaterialConfig>>::Key);
	return AppearanceNames;
}