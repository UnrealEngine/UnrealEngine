// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASTOpObjectLoad.h"
#include "ASTOpParameter.h"
#include "ASTOpSoftObjectConstant.h"
#include "CodeGenerator.h"

#include "MuT/NodeMaterialObject.h"
#include "MuT/NodeMaterialObjectParameter.h"
#include "MuT/NodeMaterialObjectReference.h"


namespace UE::Mutable::Private
{
	void CodeGenerator::GenerateMaterialObject(FMaterialObjectGenerationResult& Result, const FGenericGenerationOptions& Options, const Ptr<const NodeMaterialObject>& Node)
	{
		if (!Node)
		{
			Result = FMaterialObjectGenerationResult();
			return;
		}

		FGeneratedCacheKey Key;
		Key.Node = Node;
		Key.Options = Options;
		{
			UE::TUniqueLock Lock(GeneratedMaterialObjects.Mutex);
			if (const FGeneratedMaterialObjectsMap::ValueType* Found = GeneratedMaterialObjects.Map.Find(Key))
			{
				Result = *Found;
				return;
			}
		}

		switch (Node->GetType()->Type)
		{
		case Node::EType::MaterialObjectParameter:
			GenerateMaterialObject_Parameter(Result, Options, static_cast<const NodeMaterialObjectParameter*>(Node.get()));
			break;

		case Node::EType::MaterialObjectReference:
			GenerateMaterialObject_Reference(Result, Options, static_cast<const NodeMaterialObjectReference*>(Node.get()));
			break;

		default:
			unimplemented();
		}

		{
			UE::TUniqueLock Lock(GeneratedMaterialObjects.Mutex);
			GeneratedMaterialObjects.Map.Add(Key, Result);
		}
	}


	void CodeGenerator::GenerateMaterialObject_Parameter(FMaterialObjectGenerationResult& Result, const FGenericGenerationOptions& Options, const NodeMaterialObjectParameter* Node)
	{
		Ptr<ASTOpParameter> ParameterOp;

		Ptr<ASTOpParameter>* Found = nullptr;
		{
			UE::TUniqueLock Lock(FirstPass.ParameterNodes.Mutex);
			Found = FirstPass.ParameterNodes.GenericParametersCache.Find(Node);
			if (!Found)
			{
				ParameterOp = new ASTOpParameter();
				ParameterOp->Type = EOpType::SO_PARAMETER;

				ParameterOp->Parameter.Name = Node->Name;
				bool bParseOk = FGuid::Parse(Node->UID, ParameterOp->Parameter.UID);
				check(bParseOk);
				ParameterOp->Parameter.Type = EParameterType::Material;
				ParameterOp->Parameter.DefaultValue.Set<FParamSoftObjectType>(FParamSoftObjectType());

				FirstPass.ParameterNodes.GenericParametersCache.Add(Node, ParameterOp);
			}
			else
			{
				ParameterOp = *Found;
			}
		}

		if (!Found)
		{
			for (const Ptr<NodeRange>& RangeNode : Node->Ranges)
			{
				FRangeGenerationResult RangeResult;
				GenerateRange(RangeResult, Options, RangeNode);
				ParameterOp->Ranges.Emplace(ParameterOp.get(), RangeResult.sizeOp, RangeResult.rangeName, RangeResult.rangeUID);
			}
		}

		Ptr<ASTOpObjectLoad> LoadOp = new ASTOpObjectLoad();
		LoadOp->SoftObject = ParameterOp;

		Result.MaterialObjectOp = LoadOp;
	}


	void CodeGenerator::GenerateMaterialObject_Reference(FMaterialObjectGenerationResult& Result, const FGenericGenerationOptions& Options, const NodeMaterialObjectReference* Node)
	{
		Ptr<ASTOpSoftObjectConstant> SoftObjectOp = new ASTOpSoftObjectConstant();
		SoftObjectOp->ObjectId = Node->ObjectId;

		Ptr<ASTOpObjectLoad> LoadOp = new ASTOpObjectLoad();
		LoadOp->SoftObject = SoftObjectOp;

		Result.MaterialObjectOp = LoadOp;
	}
}
