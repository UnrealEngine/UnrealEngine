// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCO/CustomizableObjectSkeletalMesh.h"

#include "MuCO/CustomizableObjectSystem.h"
#include "MuCO/CustomizableObjectSystemPrivate.h"

#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectInstancePrivate.h"
#include "MuCO/CustomizableObjectMeshUpdate.h"

#include "Rendering/SkeletalMeshRenderData.h"
#include "Animation/SkinWeightProfile.h"

FName GenerateUniqueNameFromCOInstance(const UCustomizableObjectInstance& Instance, FName ComponentName)
{
	FString BaseName = FString("SK_") + Instance.GetCustomizableObject()->GetName()+ FString("_") + ComponentName.ToString();
	FName SkeletalMeshName = MakeUniqueObjectName(GetTransientPackage(), USkeletalMesh::StaticClass(), FName(BaseName), 
							                      EUniqueObjectNameOptions::GloballyUnique);

	return SkeletalMeshName;
}


UCustomizableObjectSkeletalMesh* UCustomizableObjectSkeletalMesh::CreateSkeletalMesh(const UCustomizableObjectInstance& Instance, FName ComponentName)
{
	FName SkeletalMeshName = GenerateUniqueNameFromCOInstance(Instance, ComponentName);
	UCustomizableObjectSkeletalMesh* OutSkeletalMesh = NewObject<UCustomizableObjectSkeletalMesh>(GetTransientPackage(), SkeletalMeshName, RF_Transient);
	
	return OutSkeletalMesh;
}


void UCustomizableObjectSkeletalMesh::InitMutableStreamingData(const TSharedRef<FUpdateContextPrivate>& InOperationData, const FName& ComponentName, const int32 FirstLOD, const int32 LODCount)
{
	UCustomizableObject& CustomizableObject = *InOperationData->Object;

	ModelStreamableBulkData = CustomizableObject.GetPrivate()->GetModelStreamableBulkData();
	
	// Debug info
	CustomizableObjectPathName = GetNameSafe(&CustomizableObject);

	// Init properties
	Model = CustomizableObject.GetPrivate()->GetModel();

	Parameters = InOperationData->Parameters;
	State = InOperationData->GetCapturedDescriptor().GetState();

	MeshIDs.Init(MAX_uint64, MAX_MESH_LOD_COUNT);

	for (int32 LODIndex = InOperationData->FirstLODAvailable[ComponentName]; LODIndex < LODCount; ++LODIndex)
	{
		const FInstanceUpdateData::FLOD& LOD = InOperationData->InstanceUpdateData.LODs[FirstLOD + LODIndex];
		MeshIDs[LODIndex] = LOD.MeshID;
	}

	const UModelResources& ModelResources = CustomizableObject.GetPrivate()->GetModelResourcesChecked();

	for (const FSkinWeightProfileInfo& SkinWeightProfile : GetSkinWeightProfiles())
	{
		const FMutableSkinWeightProfileInfo* ProfileInfo = ModelResources.SkinWeightProfilesInfo.FindByPredicate(
			[&SkinWeightProfile](const FMutableSkinWeightProfileInfo& P) { return P.Name == SkinWeightProfile.Name; });

		if (ensure(ProfileInfo))
		{
			SkinWeightProfileIDs.Add({ ProfileInfo->NameId, ProfileInfo->Name });
		}
	}
}


bool UCustomizableObjectSkeletalMesh::StreamIn(int32 NewMipCount, bool bHighPrio)
{
	check(IsInGameThread());

	FSkeletalMeshRenderData* RenderData = GetResourceForRendering();
	if (!RenderData || !RenderData->IsInitialized())
	{
		return false;
	}

	if (!HasPendingInitOrStreaming() && CachedSRRState.StreamIn(NewMipCount))
	{
		FRenderAssetUpdate::EThreadType CreateResourcesThread = GRHISupportsAsyncTextureCreation
			? FRenderAssetUpdate::TT_Async
			: FRenderAssetUpdate::TT_Render;

		PendingUpdate = new FCustomizableObjectMeshStreamIn(this, bHighPrio, CreateResourcesThread, ModelStreamableBulkData);

		return !PendingUpdate->IsCancelled();
	}
	return false;
}
