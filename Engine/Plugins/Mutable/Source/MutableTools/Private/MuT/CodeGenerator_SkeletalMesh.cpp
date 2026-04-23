// Copyright Epic Games, Inc. All Rights Reserved.

#include "CodeGenerator.h"

#include "ASTOpSkeletalMeshNew.h"
#include "MuT/NodeSkeletalMesh.h"
#include "MuT/NodeSkeletalMeshConvert.h"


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
    	Key.Options = Options;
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
    	TArray<FLODTask> LODTasks;
    	LODTasks.SetNum(Node->LODs.Num());
    	
    	// Launch tasks for each lod, making sure each LOD depends on the previous one.
    	FLODTask LastLODTask;
    	for (int32 LODIndex = 0; LODIndex < Node->LODs.Num(); ++LODIndex)
    	{
    		if (const NodeLOD* LODNode = Node->LODs[LODIndex].get())
    		{
    			FLODGenerationOptions LODOptions(Options, LODIndex, Options.Component);
				
    			bool bWasEmpty = false;
    			LastLODTask = GenerateLOD(LODOptions, LODNode, LastLODTask);
    			LODTasks[LODIndex] = LastLODTask;
    		}
    		else
    		{
    			LODTasks[LODIndex] = Tasks::MakeCompletedTask<FLODGenerationResult>();
    		}
    	}

    	// Create the expression for each component in this object
    	Ptr<ASTOpSkeletalMeshNew> SkeletalMeshOp = new ASTOpSkeletalMeshNew();
    	for (FLODTask& LODTask : LODTasks)
    	{
    		WaitTask(LODTask);
			
    		FLODGenerationResult LODResult = LODTask.GetResult();
    		SkeletalMeshOp->LODs.Emplace(SkeletalMeshOp, LODResult.LODOp);

    		for (const FLODGenerationResult::FMaterialSlot& MaterialSlot : LODResult.MaterialSlots)
    		{
    			if (SkeletalMeshOp->MaterialSlotIds.Find(MaterialSlot.Id) == INDEX_NONE)
    			{
    				SkeletalMeshOp->MaterialSlotIds.Add(MaterialSlot.Id);
    				SkeletalMeshOp->MaterialSlotMaterials.Add(ASTChild(SkeletalMeshOp, MaterialSlot.Material));
    				SkeletalMeshOp->MaterialSlotNames.Add(MaterialSlot.SlotName);
    				SkeletalMeshOp->MaterialSlotExternalIds.Add(MaterialSlot.ExternalId);
    			}
    		}
    	}

    	Result.SkeletalMeshOp = SkeletalMeshOp;
    }


    void CodeGenerator::GenerateSkeletalMesh_Convert(FSkeletalMeshGenerationResult& OutResult, const FSkeletalMeshGenerationOptions&, const NodeSkeletalMeshConvert*)
    {
    	// TODO SKMPIN
    }
}
