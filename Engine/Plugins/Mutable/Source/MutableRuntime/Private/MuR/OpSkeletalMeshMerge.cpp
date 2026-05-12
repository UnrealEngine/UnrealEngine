// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/OpSkeletalMeshMerge.h"

#include "MuR/SkeletalMesh.h"
#include "MuR/LOD.h"
#include "MuR/Mesh.h"
#include "MuR/Material.h"
#include "MuR/OpMeshMerge.h"

// Temp 
#include "MuR/Operations.h"
#include "MuR/TVariant.h"
#include "MuR/ManagedPointer.h"
#include "MuR/Platform.h"

#include "UObject/StrongObjectPtr.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/MorphTargetVertexCodec.h"

#include "Algo/Count.h"

#include "MuR/MutableTrace.h"
#include "MuR/MutableRuntimeModule.h"

namespace UE::Mutable::Private
{
	void SkeletalMeshMerge(FSkeletalMesh& Result, const FSkeletalMesh& BaseMesh, const FSkeletalMesh& AddedMesh)
	{
		MUTABLE_CPUPROFILER_SCOPE(SkeletalMeshMerge);

		// TODO SKMPIN
		// TODO: Append FMeshes instead of merging them and implement a new op 
		// to format the data when copying to the USkeletalMesh render data (async). 
		// 
		// TODO: Append Skeletons and Pose
		// TODO: Append PhysicsBodies
		FOperation::ADDRESS AdTest = 0;

		// Merge Materials
		const int32 NumMaterialSlots = BaseMesh.MaterialSlotIds.Num() + AddedMesh.MaterialSlotIds.Num();
		Result.MaterialSlotExternalIds.Reset(NumMaterialSlots);
		Result.MaterialSlotIds.Reset(NumMaterialSlots);
		Result.MaterialSlotMaterials.Reset(NumMaterialSlots);
		Result.MaterialSlotNames.Reset(NumMaterialSlots);

		Result.MaterialSlotExternalIds.Append(BaseMesh.MaterialSlotExternalIds);
		Result.MaterialSlotIds.Append(BaseMesh.MaterialSlotIds);
		Result.MaterialSlotMaterials.Append(BaseMesh.MaterialSlotMaterials);
		Result.MaterialSlotNames.Append(BaseMesh.MaterialSlotNames);

		for (int32 Index = 0; Index < AddedMesh.MaterialSlotIds.Num(); ++Index)
		{
			if (Result.MaterialSlotIds.Find(AddedMesh.MaterialSlotIds[Index]) == INDEX_NONE)
			{
				Result.MaterialSlotExternalIds.Add(AddedMesh.MaterialSlotExternalIds[Index]);
				Result.MaterialSlotIds.Add(AddedMesh.MaterialSlotIds[Index]);
				Result.MaterialSlotMaterials.Add(AddedMesh.MaterialSlotMaterials[Index]);
				Result.MaterialSlotNames.Add(AddedMesh.MaterialSlotNames[Index]);
			}
		}

		// Merge LODs
		

		// Merge Streaming Settings // TODO SKMPIN. Remove.
		Result.FirstLODAvailable = FMath::Min(BaseMesh.FirstLODAvailable, AddedMesh.FirstLODAvailable);
		Result.FirstLODResident = FMath::Min(BaseMesh.FirstLODResident, AddedMesh.FirstLODResident);
	}	
}
