// Copyright Epic Games, Inc. All Rights Reserved.

#include "CodeGenerator.h"

#include "ASTOpSkeletalMeshNew.h"
#include "MuT/NodeSkeletalMeshConvert.h"
#include "MuT/NodeSkeletalMeshObjectConvert.h"
#include "MuT/NodeSkeletalMeshObjectParameter.h"


namespace UE::Mutable::Private
{
    void CodeGenerator::GenerateSkeletalMeshObject(FSkeletalMeshObjectGenerationResult& Result, const FSkeletalMeshGenerationOptions& Options, const Ptr<const NodeSkeletalMeshObject>& Node)
    {
    	if (!Node)
    	{
    		Result = FSkeletalMeshObjectGenerationResult();
    		return;
    	}

    	// See if it was already generated
    	FGeneratedCacheKey Key;
    	Key.Node = Node;
    	Key.Options = Options.GenericOptions;
	    {
    		UE::TUniqueLock Lock(GeneratedSkeletalMeshObjects.Mutex);
    		FGeneratedSkeletalMeshObjectsMap::ValueType* Found = GeneratedSkeletalMeshObjects.Map.Find(Key);
    		if (Found)
    		{
    			Result = *Found;
    			return;
    		}
	    }

    	// Generate for each different type of node
    	switch (Node->GetType()->Type)
    	{
	    case Node::EType::SkeletalMeshObjectConvert:
    		GenerateSkeletalMeshObject_Convert(Result, Options, static_cast<const NodeSkeletalMeshObjectConvert*>(Node.get()));
    		break;

	    case Node::EType::SkeletalMeshObjectParameter:
    		GenerateSkeletalMeshObject_Parameter(Result, Options, static_cast<const NodeSkeletalMeshObjectParameter*>(Node.get()));
    		break;
			
	    default:
    		unimplemented();
    	}
    	
    	// Cache the result
	    {
    		UE::TUniqueLock Lock(GeneratedSkeletalMeshObjects.Mutex);
    		GeneratedSkeletalMeshObjects.Map.Add(Key, Result);
	    }
    }


    void CodeGenerator::GenerateSkeletalMeshObject_Convert(FSkeletalMeshObjectGenerationResult& OutResult, const FSkeletalMeshGenerationOptions&, const NodeSkeletalMeshObjectConvert*)
    {
    	// TODO SKMPIN
    }


    void CodeGenerator::GenerateSkeletalMeshObject_Parameter(FSkeletalMeshObjectGenerationResult& Result, const FSkeletalMeshGenerationOptions& Options, const NodeSkeletalMeshObjectParameter* Node)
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
				GenerateRange(rangeResult, Options.GenericOptions, Node->Ranges[a]);
				op->Ranges.Emplace(op.get(), rangeResult.sizeOp, rangeResult.rangeName, rangeResult.rangeUID);
			}
		}

		Result.SkeletalMeshOp = op;
	}
}
