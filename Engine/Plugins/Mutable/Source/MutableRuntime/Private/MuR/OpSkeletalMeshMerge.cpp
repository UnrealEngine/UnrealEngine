// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/OpSkeletalMeshMerge.h"

#include "MuR/CodeRunner.h"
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
	void SkeletalMeshMerge(FSkeletalMesh& Result, const FSkeletalMesh& AddedMesh)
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
		const int32 NumLODs = FMath::Max(Result.LODs.Num(), AddedMesh.LODs.Num());
		Result.LODs.SetNum(NumLODs);

		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			if (AddedMesh.LODs.IsValidIndex(LODIndex))
			{
				if (Result.LODs[LODIndex])
				{
					TManagedPtr<FLOD> MutableLOD = CloneOrTakeOver<FLOD>(MoveTemp(Result.LODs[LODIndex]));

					for (const TManagedPtr<const FMesh>& Mesh : AddedMesh.LODs[LODIndex]->Meshes)
					{
						if (Mesh && Mesh->GetVertexCount())
						{
							MutableLOD->Meshes.Add(Mesh);
						}
					}

					Result.LODs[LODIndex] = MutableLOD;
				}
				else
				{
					Result.LODs[LODIndex] = AddedMesh.LODs[LODIndex];
				}
			}
		}

		// Merge Streaming Settings // TODO SKMPIN. Remove.
		Result.FirstLODAvailable = FMath::Min(Result.FirstLODAvailable, AddedMesh.FirstLODAvailable);
		Result.FirstLODResident = FMath::Min(Result.FirstLODResident, AddedMesh.FirstLODResident);
	}	
}
