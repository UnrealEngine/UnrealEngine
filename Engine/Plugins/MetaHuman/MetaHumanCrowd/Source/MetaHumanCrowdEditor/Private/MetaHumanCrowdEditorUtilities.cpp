// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCrowdEditorUtilities.h"

#include "MeshBoneReduction.h"
#include "Modules/ModuleManager.h"
#include "NaniteSceneProxy.h"
#include "SkeletalMeshTypes.h"

namespace UE::MetaHuman::CrowdEditorUtilities
{

void SafeEnableNanite(TNotNull<USkeletalMesh*> Mesh)
{
	UMaterialInterface* UnsupportedMaterialReplacement = nullptr;

	if (Mesh->NaniteSettings.bEnabled)
	{
		return;
	}

	FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(Mesh);

	for (FSkeletalMaterial& SkelMaterial : Mesh->GetMaterials())
	{
		if (SkelMaterial.MaterialInterface
			&& !Nanite::IsSupportedBlendMode(*SkelMaterial.MaterialInterface))
		{
			if (!UnsupportedMaterialReplacement)
			{
				UnsupportedMaterialReplacement = LoadObject<UMaterialInterface>(nullptr, TEXTVIEW("/" UE_PLUGIN_NAME "/M_MaskedTransparent.M_MaskedTransparent"));
			}

			// If UnsupportedMaterialReplacement can't be loaded, this will be set to nullptr and 
			// should use the engine default material.
			SkelMaterial.MaterialInterface = UnsupportedMaterialReplacement;
		}
	}

	Mesh->NaniteSettings.bEnabled = true;
}

void RemoveUnusedBones(TNotNull<USkeletalMesh*> Mesh)
{
	FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(Mesh);

	IMeshBoneReductionModule& MeshBoneReductionModule = FModuleManager::Get().LoadModuleChecked<IMeshBoneReductionModule>("MeshBoneReduction");
	IMeshBoneReduction& MeshBoneReduction = *MeshBoneReductionModule.GetMeshBoneReductionInterface();
	
	const TArray<FName> ForceKeepBones;
	TArray<FName> BonesToRemove;
	MeshBoneReduction.BuildBonesToBeRemovedUsedBySkinWeights(Mesh, ForceKeepBones, BonesToRemove);

	MeshBoneReduction.ReduceBoneCounts(Mesh, ForceKeepBones, BonesToRemove, /* LODIndex */ 0, /* bIncludeBelowLODs */ true);
}

} // namespace UE::MetaHuman::CrowdEditorUtilities
