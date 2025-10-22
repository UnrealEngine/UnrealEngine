// Copyright Epic Games, Inc. All Rights Reserved.

#include "CodeGenerator.h"

#include "ASTOpAddLOD.h"
#include "MuR/SkeletalMesh.h"
#include "MuT/NodeSkeletalMesh.h"
#include "MuT/NodeSkeletalMeshParameter.h"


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

		case Node::EType::SkeletalMeshParameter:
			GenerateSkeletalMesh_Parameter(Result, Options, static_cast<const NodeSkeletalMeshParameter*>(Node.get()));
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
    	LODTasks.Reserve(Node->LODs.Num());
    	
    	// Launch tasks for each lod, making sure each LOD depends on the previous one.
    	FLODTask LastLODTask;
    	for (int32 LODIndex = 0; LODIndex < Node->LODs.Num(); ++LODIndex)
    	{
    		if (const NodeLOD* LODNode = Node->LODs[LODIndex].get())
    		{
    			FLODGenerationOptions LODOptions(Options, LODIndex, Options.Component);
				
    			bool bWasEmpty = false;
    			LastLODTask = GenerateLOD(LODOptions, LODNode, LastLODTask);
    			LODTasks.Add(LastLODTask);
    		}
    	}

    	// Create the expression for each component in this object
    	Ptr<ASTOpAddLOD> LODsOp = new ASTOpAddLOD();
    	for (FLODTask& LODTask : LODTasks)
    	{
    		if (WaitCallback.IsSet())
			{
				while (!LODTask.IsCompleted())
				{
					WaitCallback();
				}
			}
			
    		FGenericGenerationResult LODResult = LODTask.GetResult();
    		LODsOp->lods.Emplace(LODsOp, LODResult.Op);
    	}

    	Result.InstanceOp = LODsOp;
    }


    void CodeGenerator::GenerateSkeletalMesh_Parameter(FSkeletalMeshGenerationResult& Result, const FSkeletalMeshGenerationOptions& Options, const NodeSkeletalMeshParameter* Node)
	{
		Ptr<ASTOpParameter> op;

		Ptr<ASTOpParameter>* Found = nullptr;
		{
			UE::TUniqueLock Lock(FirstPass.ParameterNodes.Mutex);
			Found = FirstPass.ParameterNodes.GenericParametersCache.Find(Node);
			if (!Found)
			{
				op = new ASTOpParameter();
				op->Type = EOpType::SK_PARAMETER;

				op->Parameter.Name = Node->Name;
				bool bParseOk = FGuid::Parse(Node->UID, op->Parameter.UID);
				check(bParseOk);
				op->Parameter.Type = EParameterType::SkeletalMesh;
				op->Parameter.DefaultValue.Set<FParamSkeletalMeshType>(nullptr);

				FirstPass.ParameterNodes.GenericParametersCache.Add(Node, op);
			}
			else
			{
				op = *Found;
			}
		}

		if (!Found)
		{
			// Generate the code for the ranges
			for (int32 a = 0; a < Node->Ranges.Num(); ++a)
			{
				FRangeGenerationResult rangeResult;
				GenerateRange(rangeResult, Options, Node->Ranges[a]);
				op->Ranges.Emplace(op.get(), rangeResult.sizeOp, rangeResult.rangeName, rangeResult.rangeUID);
			}
		}

		Result.SkeletalMeshOp = op;
	}
}
