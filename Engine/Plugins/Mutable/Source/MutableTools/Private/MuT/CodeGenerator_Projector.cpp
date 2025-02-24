// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/PlatformCrt.h"
#include "Misc/AssertionMacros.h"
#include "MuR/MutableMath.h"
#include "MuR/Operations.h"
#include "MuR/Parameters.h"
#include "MuR/ParametersPrivate.h"
#include "MuR/Ptr.h"
#include "MuR/RefCounted.h"
#include "MuR/Types.h"
#include "MuT/AST.h"
#include "MuT/ASTOpConstantProjector.h"
#include "MuT/ASTOpParameter.h"
#include "MuT/CodeGenerator.h"
#include "MuT/ErrorLog.h"
#include "MuT/NodeProjector.h"
#include "MuT/NodeProjectorPrivate.h"
#include "MuT/NodeRange.h"
#include "map"


namespace mu
{

	//-------------------------------------------------------------------------------------------------
	FProjector ProjectorFromNode(const NodeProjectorConstant::Private& node)
	{
		FProjector p;
		p.type = node.Type;
		p.position[0] = node.m_position[0];
		p.position[1] = node.m_position[1];
		p.position[2] = node.m_position[2];
		p.direction[0] = node.m_direction[0];
		p.direction[1] = node.m_direction[1];
		p.direction[2] = node.m_direction[2];
		p.up[0] = node.m_up[0];
		p.up[1] = node.m_up[1];
		p.up[2] = node.m_up[2];
		p.scale[0] = node.m_scale[0];
		p.scale[1] = node.m_scale[1];
		p.scale[2] = node.m_scale[2];
		p.projectionAngle = node.m_projectionAngle;

		return p;
	}


	//-------------------------------------------------------------------------------------------------
	void CodeGenerator::GenerateProjector(FProjectorGenerationResult& OutResult, const FGenericGenerationOptions& Options, const Ptr<const NodeProjector>& Untyped)
	{
		if (!Untyped)
		{
			OutResult = FProjectorGenerationResult();
			return;
		}

		// See if it was already generated
		FGeneratedCacheKey Key;
		Key.Node = Untyped;
		Key.Options = Options;
		{
			UE::TUniqueLock Lock(GeneratedProjectors.Mutex);
			FGeneratedProjectorsMap::ValueType* Found = GeneratedProjectors.Map.Find(Key);
			if (Found)
			{
				OutResult = *Found;
				return;
			}
		}

		// Generate for each different type of node
		if ( Untyped->GetType()== NodeProjectorConstant::GetStaticType() )
		{
			GenerateProjector_Constant(OutResult, Options, static_cast<const NodeProjectorConstant*>(Untyped.get()));
		}
		else if (Untyped->GetType() == NodeProjectorParameter::GetStaticType() )
		{
			GenerateProjector_Parameter(OutResult, Options, static_cast<const NodeProjectorParameter*>(Untyped.get()));
		}
		else
		{
			check(false);
		}


		// Cache the result
		{
			UE::TUniqueLock Lock(GeneratedProjectors.Mutex);
			GeneratedProjectors.Map.Add(Key, OutResult);
		}
	}


	//-------------------------------------------------------------------------------------------------
	void CodeGenerator::GenerateProjector_Constant(FProjectorGenerationResult& result, const FGenericGenerationOptions& Options,
		const Ptr<const NodeProjectorConstant>& constant)
	{
		const NodeProjectorConstant::Private& node = *constant->GetPrivate();

		Ptr<ASTOpConstantProjector> op = new ASTOpConstantProjector();
		op->value = ProjectorFromNode(node);

		result.op = op;
		result.type = op->value.type;
	}


	//-------------------------------------------------------------------------------------------------
	void CodeGenerator::GenerateProjector_Parameter(FProjectorGenerationResult& OutResult, const FGenericGenerationOptions& Options,
		const Ptr<const NodeProjectorParameter>& ParamNode)
	{
		const NodeProjectorParameter::Private& node = *ParamNode->GetPrivate();

		Ptr<ASTOpParameter> op;

		Ptr<ASTOpParameter>* Found = nullptr;
		{
			UE::TUniqueLock Lock(FirstPass.ParameterNodes.Mutex);
			Found = FirstPass.ParameterNodes.Map.Find(node.m_pNode);
			if (!Found)
			{
				FParameterDesc param;
				param.Name = node.Name;
				bool bParseOk = FGuid::Parse(node.UID, param.UID);
				check(bParseOk);
				param.Type = EParameterType::Projector;

				FProjector p = ProjectorFromNode(node);
				param.DefaultValue.Set<FParamProjectorType>(p);

				op = new ASTOpParameter();
				op->Type = EOpType::PR_PARAMETER;
				op->Parameter = param;

				FirstPass.ParameterNodes.Map.Add(node.m_pNode, op);
			}
			else
			{
				op = *Found;
			}
		}

		if (!Found)
		{
			// Generate the code for the ranges
			for (int32 a = 0; a < node.Ranges.Num(); ++a)
			{
				FRangeGenerationResult rangeResult;
				GenerateRange(rangeResult, Options, node.Ranges[a]);
				op->Ranges.Emplace(op.get(), rangeResult.sizeOp, rangeResult.rangeName, rangeResult.rangeUID);
			}
		}

		const FProjector& Projector = op->Parameter.DefaultValue.Get<FParamProjectorType>();
		OutResult.type = Projector.type;
		OutResult.op = op;
	}


	//-------------------------------------------------------------------------------------------------
	void CodeGenerator::GenerateMissingProjectorCode(FProjectorGenerationResult& result,
		const void* errorContext)
	{
		// Log an error message
		ErrorLog->Add("Required projector connection not found.", ELMT_ERROR, errorContext);

		FProjector p;
		p.type = EProjectorType::Planar;

		p.direction[0] = 1;
		p.direction[1] = 0;
		p.direction[2] = 0;

		p.up[0] = 0;
		p.up[1] = 0;
		p.up[2] = 1;

		p.position[0] = 0.0f;
		p.position[1] = 0.0f;
		p.position[2] = 0.0f;

		p.scale[0] = 1.0f;
		p.scale[1] = 1.0f;

		Ptr<ASTOpConstantProjector> op = new ASTOpConstantProjector();
		op->value = p;

		result.op = op;
		result.type = p.type;
	}

}
