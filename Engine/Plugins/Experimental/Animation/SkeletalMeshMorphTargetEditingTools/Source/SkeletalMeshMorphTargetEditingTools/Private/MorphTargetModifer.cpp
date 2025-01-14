// Copyright Epic Games, Inc. All Rights Reserved.


#include "MorphTargetModifier.h"

#include "MeshDescription.h"
#include "MeshUtilities.h"
#include "Animation/MorphTarget.h"
#include "SkeletalMeshAttributes.h"
#include "Modules/ModuleManager.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Engine/SkeletalMesh.h"
#include "MeshDescription.h"

bool UMorphTargetModifier::Init(USkeletalMesh* InSkeletalMesh, const int32 InLODIndex)
{
	LODIndex = 0;
	SkeletalMesh = nullptr;
	MeshDescription.Reset();

#if WITH_EDITORONLY_DATA
	// validate supplied skeletal mesh exists
	if (!InSkeletalMesh)
	{
		UE_LOG(LogAnimation, Error, TEXT("MorphTarget Modifier: No skeletal mesh supplied to load."));
		return false;
	}

	// verify user is not trying to modify one of the core engine assets
	if (InSkeletalMesh->GetPathName().StartsWith(TEXT("/Engine/")))
	{
		UE_LOG(LogAnimation, Error, TEXT("MorphTarget Modifier: Cannot modify built-in engine asset."));
		return false;
	}
	
	// check LODIndex
	if (!InSkeletalMesh->IsValidLODIndex(InLODIndex))
	{
		UE_LOG(LogAnimation, Error, TEXT("MorphTarget Modifier: Invalid LODIndex."));
		return false;
	}

	// store pointer to mesh and instantiate a mesh description for commiting changes
	SkeletalMesh = InSkeletalMesh;
	LODIndex = InLODIndex;

	// store mesh description to edit
	MeshDescription = MakeUnique<FMeshDescription>();
	SkeletalMesh->CloneMeshDescription(LODIndex, *MeshDescription);
	if (MeshDescription->IsEmpty())
	{
		UE_LOG(LogAnimation, Error, TEXT("MorphTarget Modifier: mesh description is emtpy."));
		return false;
	}

	return true;

#else
	ensureMsgf(false, TEXT("MorphTarget Modifier is an editor only feature."));
	return false;
#endif
}

bool UMorphTargetModifier::GetMorphTargetNames(TArray<FName>& OutNames) const
{	
	check(SkeletalMesh);

	OutNames.Reset();
	for (const UMorphTarget* MorphTarget : SkeletalMesh->GetMorphTargets())
	{
		OutNames.Add(MorphTarget->GetFName());
	}
	
	return false;
}

bool UMorphTargetModifier::GetMorphTargets(TArray<UMorphTarget*>& OutMorphTargets) const
{
	check(SkeletalMesh);

	OutMorphTargets = SkeletalMesh->GetMorphTargets();

	return false;
}

UMorphTarget* UMorphTargetModifier::FindMorphTarget(const FName& Name) const
{
	check(SkeletalMesh);
	if (Name.IsNone() || !Name.IsValid())
	{
		return nullptr;
	}

	int32 Index;
	return SkeletalMesh->FindMorphTargetAndIndex(Name, Index);
}

bool UMorphTargetModifier::AddMorphTarget(const FName& Name, const FMeshDescription& TargetMesh) const
{
	// Check Name
	if (Name.IsNone() || !Name.IsValid())
	{
		return false;
	}
	// Check if already has morph with given name
	if (FindMorphTarget(Name))
	{
		return false;
	}
	
	// Compute Deltas
	const TArray<FMorphTargetDelta> Deltas = ComputeDeltas(SkeletalMesh, LODIndex, TargetMesh, *MeshDescription);

	// Allocate New MorphTarget
	UMorphTarget* MorphTarget = NewObject<UMorphTarget>(SkeletalMesh, Name);

	// Get Source MeshModel
	const FSkeletalMeshModel* MeshModel = SkeletalMesh->GetImportedModel();
	const FSkeletalMeshLODModel& MeshLODModel = MeshModel->LODModels[LODIndex];
	const TArray<FSkelMeshSection>& Sections = MeshLODModel.Sections;

	// Populate Deltas
	MorphTarget->PopulateDeltas(Deltas, LODIndex, Sections, false /*bCompareNormals*/, false/*bGeneratedByReductionSetting*/);
	
	// Skip if not deltas found.
	if (!MorphTarget->HasValidData())
	{
		MorphTarget->ConditionalBeginDestroy();
		return false;
	}

	// Register Morph Target
	if (SkeletalMesh->RegisterMorphTarget(MorphTarget, false /*bInvalidateRenderData*/))
	{
		// PostEditChange will be called after going out of scope.
		// This will run the following chain: ImportedData -> SourceModel -> RenderData
		{
			FScopedSkeletalMeshPostEditChange ScopedPostEditChange(SkeletalMesh);

			// Update MorphTargetIndexMap
			SkeletalMesh->InitMorphTargets();

			// CreateImportDataFromLODModel will create the BulkData from LODModel, but only if there is no existing data.
			// so we have to remove it first.
			SkeletalMesh->ClearMeshDescriptionAndBulkData(LODIndex);

			const IMeshUtilities& MeshUtilities = FModuleManager::Get().LoadModuleChecked<IMeshUtilities>("MeshUtilities");
			MeshUtilities.CreateImportDataFromLODModel(SkeletalMesh);
		}

		SkeletalMesh->MarkPackageDirty();

		return true;
	}

	return false;
}

bool UMorphTargetModifier::UpdateMorphTarget(const FName& Name, const FMeshDescription& TargetMesh) const
{
	// Check if already has morph with given name
	UMorphTarget* ExistingMorphTarget = FindMorphTarget(Name);
	if (!ExistingMorphTarget)
	{
		return false;
	}
	
	// Compute Deltas
	const TArray<FMorphTargetDelta> Deltas = ComputeDeltas(SkeletalMesh, LODIndex, TargetMesh, *MeshDescription);

	// Get Source MeshModel
	const FSkeletalMeshModel* MeshModel = SkeletalMesh->GetImportedModel();
	const FSkeletalMeshLODModel& MeshLODModel = MeshModel->LODModels[LODIndex];
	const TArray<FSkelMeshSection>& Sections = MeshLODModel.Sections;

	{
		FScopedSkeletalMeshPostEditChange ScopedPostEditChange(SkeletalMesh);
		
		ExistingMorphTarget->Modify();
		// Populate Deltas
		ExistingMorphTarget->PopulateDeltas(Deltas, LODIndex, Sections, false /*bCompareNormals*/, false/*bGeneratedByReductionSetting*/);
	
		// Skip if not deltas found.
		// if (!ExistingMorphTarget->HasValidData())
		// {
		// 	check(false);
		// 	//TODO: do something about it
		// 	return false;
		// }
		// PostEditChange will be called after going out of scope.
		// This will run the following chain: ImportedData -> SourceModel -> RenderData
		{
			// CreateImportDataFromLODModel will create the BulkData from LODModel, but only if there is no existing data.
			// so we have to remove it first.
			SkeletalMesh->ClearMeshDescriptionAndBulkData(LODIndex);

			const IMeshUtilities& MeshUtilities = FModuleManager::Get().LoadModuleChecked<IMeshUtilities>("MeshUtilities");
			MeshUtilities.CreateImportDataFromLODModel(SkeletalMesh);
		}

		SkeletalMesh->MarkPackageDirty();

		return true;
	}
	
	return true;
}

bool UMorphTargetModifier::ApplyMorphTarget(const FName& Name, FMeshDescription& OutMesh, const float Weight) const
{
	check(SkeletalMesh);

	// Find MorphTarget
	if (UMorphTarget* MorphTarget = FindMorphTarget(Name))
	{
		// Make sure we have data for this LOD
		if (MorphTarget->HasDataForLOD(LODIndex))
		{
			const FMorphTargetLODModel& MorphModel = MorphTarget->GetMorphLODModels()[LODIndex];
			const TArray<FMorphTargetDelta>& MorphTargetDeltas = MorphModel.Vertices;

			// Get MeshDescription Vertices	
			TVertexAttributesRef<FVector3f> OutMeshVertexPositions = OutMesh.GetVertexPositions();
			const int32 NumElements = OutMeshVertexPositions.GetNumElements();

			const TArray<int32>& RenderToImportedMap = SkeletalMesh->GetImportedModel()->LODModels[LODIndex].MeshToImportVertexMap;
			
			for (const FMorphTargetDelta& MorphTargetDelta : MorphTargetDeltas)
			{
				// Check if valid Index
				const int32 VertexIndex = RenderToImportedMap[MorphTargetDelta.SourceIdx];
					
				if (VertexIndex >= 0 && VertexIndex < NumElements)
				{
					OutMeshVertexPositions[VertexIndex] += MorphTargetDelta.PositionDelta * Weight;
				}
			}

			return true;
		}
	}

	return false;
}

//bool UMorphTargetModifier::ApplyMorphTarget(const FName& Name, UE::Geometry::FDynamicMesh3* OutMesh, const float Weight) const
//{
//	check(SkeletalMesh);
//
//	// Find MorphTarget
//	if (UMorphTarget* MorphTarget = FindMorphTarget(Name))
//	{
//		// Make sure we have data for this LOD
//		if (MorphTarget->HasDataForLOD(LODIndex))
//		{
//			const FMorphTargetLODModel& MorphModel = MorphTarget->GetMorphLODModels()[LODIndex];
//			const TArray<FMorphTargetDelta>& MorphTargetDeltas = MorphModel.Vertices;
//
//			//TVertexAttributesRef<FVector3f> OutMeshVertexPositions = OutMesh.GetVertexPositions();
//			//const int32 NumElements = OutMeshVertexPositions.GetNumElements();
//			const int32 NumElements = OutMesh->VertexCount();
//
//			for (const FMorphTargetDelta& MorphTargetDelta : MorphTargetDeltas)
//			{
//				// Check if valid Index
//				const int32 VertexIndex = MorphTargetDelta.SourceIdx;
//				if (VertexIndex >= 0 && VertexIndex < NumElements)
//				{
//					const FVector3d Position = OutMesh->GetVertex(VertexIndex);
//					OutMesh->SetVertex(VertexIndex, Position + FVector3d(MorphTargetDelta.PositionDelta));
//				}
//			}
//
//			return true;
//		}
//	}
//
//	return false;
//}


//bool UMorphTargetModifier::AddMorphTarget(const FName& Name, const USkeletalMesh* Target) const
//{
//
//	return false;
//}


bool UMorphTargetModifier::RemoveMorphTarget(const FName& Name) const
{
	check(SkeletalMesh);

	// Find MorphTarget
	if (UMorphTarget* MorphTarget = FindMorphTarget(Name))
	{
		// PostEditChange will be called after going out of scope.
		// This will run the following chain: ImportedData -> SourceModel -> RenderData
		{
			FScopedSkeletalMeshPostEditChange ScopedPostEditChange(SkeletalMesh);

			// Unregister MorphTargets
			// This needs to be under the ScopedPostEdit to avoid triggerring a build that will recreate the morph targets stored in the LODImportData.
			SkeletalMesh->UnregisterMorphTarget(MorphTarget);

			// CreateImportDataFromLODModel will create the BulkData from LODModel, but only if there is no existing data.
			// so we have to remove it first.
			for (int32 InLODIndex = 0; InLODIndex < SkeletalMesh->GetLODNum(); ++InLODIndex)
			{
				SkeletalMesh->ClearMeshDescriptionAndBulkData(InLODIndex);
			}

			const IMeshUtilities& MeshUtilities = FModuleManager::Get().LoadModuleChecked<IMeshUtilities>("MeshUtilities");
			MeshUtilities.CreateImportDataFromLODModel(SkeletalMesh);
		}

		SkeletalMesh->MarkPackageDirty();
	}

	return true;
}


bool UMorphTargetModifier::RemoveAllMorphTargets() const
{
	check(SkeletalMesh);

	// Skip of already empty.
	if (SkeletalMesh->GetMorphTargets().IsEmpty())
	{
		return false;
	}

	// PostEditChange will be called after going out of scope.
	// This will run the following chain: ImportedData -> SourceModel -> RenderData
	{
		FScopedSkeletalMeshPostEditChange ScopedPostEditChange(SkeletalMesh);

		// Remove All Targets
		// This needs to be under the ScopedPostEdit to avoid triggerring a build that will recreate the morph targets stored in the LODImportData.
		SkeletalMesh->UnregisterAllMorphTarget();

		// CreateImportDataFromLODModel will create the BulkData from LODModel, but only if there is no existing ImportedData.
		// so we have to remove it first.
		for (int32 InLODIndex = 0; InLODIndex < SkeletalMesh->GetLODNum(); ++InLODIndex)
		{
			SkeletalMesh->ClearMeshDescriptionAndBulkData(InLODIndex);
		}

		const IMeshUtilities& MeshUtilities = FModuleManager::Get().LoadModuleChecked<IMeshUtilities>("MeshUtilities");
		MeshUtilities.CreateImportDataFromLODModel(SkeletalMesh);
	}

	SkeletalMesh->MarkPackageDirty();

	return true;
}

bool UMorphTargetModifier::RenameMorphTarget(const FName& InOldMorphTargetName, const FName& InNewMorphTargetName)
{
	return false;
}

bool UMorphTargetModifier::CommitMorphTargetsToSkeletalMesh()
{
	if (!SkeletalMesh || !MeshDescription)
	{
		UE_LOG(LogAnimation, Error, TEXT("MorphTarget Modifier: No mesh loaded. Cannot apply MorphTarget edits."));
		return false;
	}

#if WITH_EDITORONLY_DATA	
	//// update skeletal mesh
	//FlushRenderingCommands();
	//
	//SkeletalMesh->SetFlags(RF_Transactional);
	//SkeletalMesh->Modify();

	//// update the ref skeleton
	//SkeletalMesh->SetRefSkeleton(*ReferenceSkeleton);
	//SkeletalMesh->GetRefBasesInvMatrix().Reset();
	//SkeletalMesh->CalculateInvRefMatrices();
	//
	//// update skeletal mesh LOD (cf. USkeletalMesh::CommitMeshDescription)
	//SkeletalMesh->CommitMeshDescription(USkeletonModifierLocals::LODIndex, *MeshDescription);

	//// update skeleton
	//USkeleton* Skeleton = SkeletalMesh->GetSkeleton();
	//Skeleton->Modify();
	//if (Skeleton->RecreateBoneTree(SkeletalMesh))
	//{
	//	Skeleton->MarkPackageDirty();	
	//}
	//
	//// must be done once the skeleton is up to date
	//SkeletalMesh->PostEditChange();

	return true;
#else
	ensureMsgf(false, TEXT("MorphTarget Modifier is an editor only feature."));
	return false;
#endif
}

bool UMorphTargetModifier::SetMorphTarget(const FName& Name, const FMeshDescription& Target) const
{

	return false;
}

TArray<FMorphTargetDelta> UMorphTargetModifier::ComputeDeltas(USkeletalMesh* InSkeletalMesh, int32 InLodIndex, const FMeshDescription& TargetMesh, const FMeshDescription& BaseMesh)
{
	const FVertexArray& TargetVertexIDs = TargetMesh.Vertices();
	const FVertexArray& BaseVertexIDs = BaseMesh.Vertices();
	
	const int32 NumVertices = BaseVertexIDs.Num();
	check(TargetVertexIDs.Num() == NumVertices)

	//const TVertexAttributesConstRef<FVector3f> TargetVertexPositions = TargetMesh.VertexAttributes().GetAttributesRef<FVector3f>(MeshAttribute::Vertex::Position);
	//const TVertexAttributesConstRef<FVector3f> BaseVertexPositions = BaseMesh.VertexAttributes().GetAttributesRef<FVector3f>(MeshAttribute::Vertex::Position);

	const TVertexAttributesConstRef<FVector3f> TargetVertexPositions = TargetMesh.GetVertexPositions();
	const TVertexAttributesConstRef<FVector3f> BaseVertexPositions = BaseMesh.GetVertexPositions();

	const TArray<int32>& RenderToImportedMap = InSkeletalMesh->GetImportedModel()->LODModels[InLodIndex].MeshToImportVertexMap;
	int32 NumRenderVerts = InSkeletalMesh->GetImportedModel()->LODModels[InLodIndex].NumVertices;
	
	TArray<FMorphTargetDelta> Deltas;
	Deltas.SetNumZeroed(NumRenderVerts);
	for (int32 RenderIndex = 0; RenderIndex < NumRenderVerts; RenderIndex++)
	{
		const FVertexID ImportedVertexID(RenderToImportedMap[RenderIndex]);
		const FVector3f& TargetVertex = TargetVertexPositions.Get(ImportedVertexID);
		const FVector3f& BaseVertex = BaseVertexPositions.Get(ImportedVertexID);

		Deltas[RenderIndex].PositionDelta = TargetVertex - BaseVertex;
		Deltas[RenderIndex].SourceIdx = RenderIndex;
	}

	return Deltas;
}


