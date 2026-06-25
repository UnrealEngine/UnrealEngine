// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/PreviewMaterial/CharacterPreviewMaterialConfig.h"

// Core
#include "Algo/Transform.h"

// Engine
#include "Engine/SkeletalMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterPreviewMaterialConfig)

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
	TArray<FName> MaterialSlots;

	if (UCharacterPreviewMaterialsConfig* Outer = GetTypedOuter<UCharacterPreviewMaterialsConfig>())
	{
		if (const TSoftObjectPtr<USkeletalMesh>* FoundMesh = Outer->ReferenceMeshes.Find(MeshName))
		{
			if (const USkeletalMesh* ReferenceMesh = FoundMesh->LoadSynchronous())
			{
				const TArray<FSkeletalMaterial>& Materials = ReferenceMesh->GetMaterials();
				MaterialSlots.Reserve(Materials.Num());

				Algo::Transform(Materials, MaterialSlots, &FSkeletalMaterial::MaterialSlotName);
			}
		}
	}

	return MaterialSlots;
}

const UCharacterPreviewMaterialConfig* UCharacterPreviewMaterialsConfig::FindConfig(FName InName) const
{
	const TObjectPtr<UCharacterPreviewMaterialConfig>* FoundConfig = Configs.Find(InName);
	return FoundConfig ? *FoundConfig : nullptr;
}

TArray<FName> UCharacterPreviewMaterialsConfig::GetAppearanceNames() const
{
	TArray<FName> AppearanceNames;
	AppearanceNames.Reserve(Configs.Num());
	Algo::Transform(Configs, AppearanceNames, &TPair<FName, TObjectPtr<UCharacterPreviewMaterialConfig>>::Key);
	return AppearanceNames;
}