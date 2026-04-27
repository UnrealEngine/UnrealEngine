// Copyright Epic Games, Inc. All Rights Reserved.

#include "CodeGenerator.h"

#include "ASTOpSkeletalMeshNew.h"
#include "ASTOpSkeletalMeshMorph.h"
#include "ASTOpSkeletalMeshMaterialModify.h"
#include "ASTOpSkeletalMeshMerge.h"
#include "ASTOpConditional.h"

#include "MuR/SkeletalMesh.h"
#include "MuT/NodeSkeletalMesh.h"
#include "MuT/NodeSkeletalMeshConvert.h"
// TODO SKM
// #include "MuT/NodeSkeletalMeshMorph.h"
//#include "MuT/NodeSkeletalMeshModify.h"
#include "MuT/NodeSkeletalMeshMerge.h"


namespace UE::Mutable::Private
{
	void CodeGenerator::GenerateSkeletalMesh(FSkeletalMeshGenerationResult& Result, const FSkeletalMeshGenerationOptions& Options, const Ptr<const NodeSkeletalMesh>& Node)
	{
		if (!Node)
		{
			Result = FSkeletalMeshGenerationResult();
			return;
		}

		// See if it was already generated
		FGeneratedCacheKey Key;
		Key.Node = Node;
		Key.Options = Options.GenericOptions;
		{
			UE::TUniqueLock Lock(GeneratedSkeletalMeshes.Mutex);
			FGeneratedSkeletalMeshesMap::ValueType* Found = GeneratedSkeletalMeshes.Map.Find(Key);
			if (Found)
			{
				Result = *Found;
				return;
			}
		}

		// Generate for each different type of node
		switch (Node->GetType()->Type)
		{
		case Node::EType::SkeletalMeshNew:
			GenerateSkeletalMesh_New(Result, Options, static_cast<const NodeSkeletalMeshNew*>(Node.get()));
			break;

		case Node::EType::SkeletalMeshConvert:
			GenerateSkeletalMesh_Convert(Result, Options, static_cast<const NodeSkeletalMeshConvert*>(Node.get()));
			break;
			// TODO SKM	
			//		case Node::EType::SkeletalMeshMorph:
			//			GenerateSkeletalMesh_Morph(Result, Options, static_cast<const NodeSkeletalMeshMorph*>(Node.get()));

			// TODO SKM
			//		case Node::EType::SkeletalMeshModify:
			//			GenerateSkeletalMesh_Modify(Result, Options, static_cast<const NodeSkeletalMeshModify*>(Node.get()));
			//			break;


		case Node::EType::SkeletalMeshMerge:
			GenerateSkeletalMesh_Merge(Result, Options, static_cast<const NodeSkeletalMeshMerge*>(Node.get()));
			break;
		default:
			unimplemented();
		}

		// Cache the result
		{
			UE::TUniqueLock Lock(GeneratedSkeletalMeshes.Mutex);
			GeneratedSkeletalMeshes.Map.Add(Key, Result);
		}
	}


	void CodeGenerator::GenerateSkeletalMesh_New(FSkeletalMeshGenerationResult& Result, const FSkeletalMeshGenerationOptions& Options, const NodeSkeletalMeshNew* Node)
	{
		FirstPassGenerator::FSkeletalMeshData* SkeletalMeshData = nullptr;
		for (FirstPassGenerator::FSkeletalMeshData& SkeletalMesh : FirstPass.SkeletalMeshes)
		{
			if (SkeletalMesh.SkeletalMeshNode == Node)
			{
				SkeletalMeshData = &SkeletalMesh;
				break;
			}
		}

		if (!SkeletalMeshData)
		{
			return;
		}

		TArray<FLODTask> LODTasks;
		LODTasks.SetNum(Node->LODs.Num());

		// Launch tasks for each lod, making sure each LOD depends on the previous one.
		FLODTask LastLODTask;
		for (int32 LODIndex = 0; LODIndex < Node->LODs.Num(); ++LODIndex)
		{
			const NodeLOD* LODNode = Node->LODs[LODIndex].get();
			if (LODNode && SkeletalMeshData->SurfacesPerLOD.IsValidIndex(LODIndex))
			{
				FLODGenerationOptions LODOptions(Options.GenericOptions, LODIndex, Options.Component, SkeletalMeshData->SurfacesPerLOD[LODIndex]);

				bool bWasEmpty = false;
				LastLODTask = GenerateLOD(LODOptions, LODNode, LastLODTask);
				LODTasks[LODIndex] = LastLODTask;
			}
			else
			{
				LODTasks[LODIndex] = Tasks::MakeCompletedTask<FLODGenerationResult>();
			}
		}

		Ptr<ASTOp> LastSkeletalMeshOp;

		// Create the expression for each component in this object
		Ptr<ASTOpSkeletalMeshNew> SkeletalMeshNewOp = new ASTOpSkeletalMeshNew();
		for (FLODTask& LODTask : LODTasks)
		{
			WaitTask(LODTask);

			FLODGenerationResult LODResult = LODTask.GetResult();
			SkeletalMeshNewOp->LODs.Emplace(SkeletalMeshNewOp, LODResult.LODOp);

			for (const FLODGenerationResult::FMaterialSlot& MaterialSlot : LODResult.MaterialSlots)
			{
				const int32 MaterialSlotIndex = SkeletalMeshNewOp->MaterialSlotIds.Find(MaterialSlot.Id);
				if (MaterialSlotIndex == INDEX_NONE)
				{
					SkeletalMeshNewOp->MaterialSlotIds.Add(MaterialSlot.Id);
					SkeletalMeshNewOp->MaterialSlotMaterials.Add(ASTChild(SkeletalMeshNewOp, MaterialSlot.Material));
					SkeletalMeshNewOp->MaterialSlotNames.Add(MaterialSlot.SlotName);
					SkeletalMeshNewOp->MaterialSlotExternalIds.Add(MaterialSlot.ExternalId);
				}

				// Hack. Due to current surface generation flow, surface switch cases are split in multiple entries with the same
				// MaterialSlot.Id. Reconstruct the op chain to avoid missing materials.
				else if (SkeletalMeshNewOp->MaterialSlotMaterials.IsValidIndex(MaterialSlotIndex) &&
					SkeletalMeshNewOp->MaterialSlotMaterials[MaterialSlotIndex].child() != MaterialSlot.Material)
				{
					if (MaterialSlot.Material && MaterialSlot.Material->GetOpType() == EOpType::MI_CONDITIONAL)
					{
						ASTOp::MapChildFunc Identity = [](const Ptr<ASTOp>& o) {return o; };

						Ptr<ASTOpConditional> NewConditional = static_cast<ASTOpConditional*>(MaterialSlot.Material->Clone(Identity).get());
						NewConditional->no = SkeletalMeshNewOp->MaterialSlotMaterials[MaterialSlotIndex].child();

						SkeletalMeshNewOp->MaterialSlotMaterials[MaterialSlotIndex] = NewConditional;
					}
				}
			}
		}

		LastSkeletalMeshOp = SkeletalMeshNewOp;

		// SK_MERGE
		if (Result.SkeletalMeshOp)
		{
			Ptr<ASTOpSkeletalMeshMerge> MergeOp = new ASTOpSkeletalMeshMerge();
			MergeOp->BaseMesh = Result.SkeletalMeshOp;
			MergeOp->AddedMesh = LastSkeletalMeshOp;
			LastSkeletalMeshOp = MergeOp;
		}

		// SK_COND
		if (SkeletalMeshData->ObjectCondition)
		{
			Ptr<ASTOpConditional> Conditional = new ASTOpConditional();
			Conditional->type = EOpType::SK_CONDITIONAL;
			Conditional->condition = SkeletalMeshData->ObjectCondition;
			Conditional->no = Result.SkeletalMeshOp;
			Conditional->yes = LastSkeletalMeshOp;
			LastSkeletalMeshOp = Conditional;
		}

		Result.SkeletalMeshOp = LastSkeletalMeshOp;
	}


    void CodeGenerator::GenerateSkeletalMesh_Convert(FSkeletalMeshGenerationResult& OutResult, const FSkeletalMeshGenerationOptions&, const NodeSkeletalMeshConvert*)
    {
    	// TODO SKMPIN
    }

// TODO SKM
//	void CodeGenerator::GenerateSkeletalMesh_Morph(FSkeletalMeshGenerationResult& Result, const FSkeletalMeshGenerationOptions& Options, const NodeSkeletalMeshMorph* Node)
//	{
//		Ptr<ASTOpSkeletalMeshMorph> SkeletalMeshMorphOp = new ASTOpSkeletalMeshMorph();
//		
//		FSkeletalMeshGenerationResult SkeletalMeshGenerationResult;
//		GenerateSkeletalMesh(SkeletalMeshGenerationResult, Options, Node->BaseSkeletalMesh);
//		SkeletalMeshMorphOp->Base = SkeletalMeshGenerationResult.SkeletalMeshOp;
//		
//		FScalarGenerationResult ScalarGenerationResult;
//		GenerateScalar(ScalarGenerationResult, Options, Node->Factor);
//		SkeletalMeshMorphOp->Factor = ScalarGenerationResult.op;
//
//		SkeletalMeshMorphOp->MorphName = Node->MorphName;
//
//		Result.SkeletalMeshOp = SkeletalMeshMorphOp;
//	}


// TODO SKM
//	void CodeGenerator::GenerateSkeletalMesh_Modify(FSkeletalMeshGenerationResult& Result, const FSkeletalMeshGenerationOptions& Options, const NodeSkeletalMeshModify* Node)
//	{
//		GenerateSkeletalMesh(Result, Options, Node->SkeletalMesh);
//		
//		for (const TPair<FName, Ptr<NodeMaterial>>& MaterialModify : Node->SlotMaterials)
//		{
//			ASTOpSkeletalMeshMaterialModify* SkeletalMeshMaterialModifyOp = new ASTOpSkeletalMeshMaterialModify;
//			
//			SkeletalMeshMaterialModifyOp->MaterialSlotNameToModify = MaterialModify.Key;
//			SkeletalMeshMaterialModifyOp->SkeletalMesh = Result.SkeletalMeshOp;
//
//			FMaterialGenerationResult MaterialResult;
//			FMaterialGenerationOptions MaterialGenerationOptions
//			{
//				.GenericOptions = Options.GenericOptions
//			};
//
//			GenerateMaterial(MaterialGenerationOptions, MaterialResult, MaterialModify.Value);
//			SkeletalMeshMaterialModifyOp->NewMaterial = MaterialResult.op;
//		
//			Result.SkeletalMeshOp = SkeletalMeshMaterialModifyOp;
//		}
//	}

    

	void CodeGenerator::GenerateSkeletalMesh_Merge(FSkeletalMeshGenerationResult& Result, const FSkeletalMeshGenerationOptions& Options, const NodeSkeletalMeshMerge* Node)
	{
		Ptr<ASTOp> Base;
		Ptr<ASTOp> Added;

		if (Node->BaseSkeletalMesh)
		{
			FSkeletalMeshGenerationResult BaseResult;
			GenerateSkeletalMesh(BaseResult, Options, Node->BaseSkeletalMesh);
			Base = BaseResult.SkeletalMeshOp;
		}

		if (Node->ToAddSkeletalMesh)
		{
			FSkeletalMeshGenerationResult AddedResult;
			GenerateSkeletalMesh(AddedResult, Options, Node->ToAddSkeletalMesh);
			Added = AddedResult.SkeletalMeshOp;
		}

		if (Base && Added)
		{
			Ptr<ASTOpSkeletalMeshMerge> SKMergeOp = new ASTOpSkeletalMeshMerge();
			SKMergeOp->BaseMesh = Base;
			SKMergeOp->AddedMesh = Added;
			Result.SkeletalMeshOp = SKMergeOp;
		}
		else
		{
			Result.SkeletalMeshOp = Base ? Base : Added;
		}
	}
}
