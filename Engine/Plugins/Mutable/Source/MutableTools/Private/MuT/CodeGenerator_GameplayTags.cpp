// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuT/CodeGenerator.h"

#include "MuT/ASTOpConditional.h"
#include "MuT/ASTOpConstantGameplayTags.h"
#include "MuT/ASTOpGameplayTagsAppend.h"
#include "MuT/ASTOpParameter.h"
#include "MuT/ASTOpSwitch.h"
#include "MuT/NodeGameplayTags.h"
#include "MuT/NodeGameplayTagsAppend.h"
#include "MuT/NodeGameplayTagsConditional.h"
#include "MuT/NodeGameplayTagsConstant.h"
#include "MuT/NodeGameplayTagsParameter.h"
#include "MuT/NodeGameplayTagsSwitch.h"


namespace UE::Mutable::Private
{
	void CodeGenerator::GenerateGameplayTags(FGameplayTagsGenerationResult& Result, const FGenericGenerationOptions& Options, const Ptr<const NodeGameplayTags>& Untyped)
	{
		if (!Untyped)
		{
			Result = FGameplayTagsGenerationResult();
			return;
		}

		FGeneratedCacheKey Key;
		Key.Node = Untyped;
		Key.Options = Options;
		if (TOptional<FGameplayTagsGenerationResult> Found = GeneratedGameplayTags.Find(Key))
		{
			Result = *Found;
			return;
		}

		if (Untyped->GetType() == NodeGameplayTagsConstant::GetStaticType())
		{
			GenerateGameplayTags_Constant(Result, Options, static_cast<const NodeGameplayTagsConstant*>(Untyped.get()));
		}
		else if (Untyped->GetType() == NodeGameplayTagsParameter::GetStaticType())
		{
			GenerateGameplayTags_Parameter(Result, Options, static_cast<const NodeGameplayTagsParameter*>(Untyped.get()));
		}
		else if (Untyped->GetType() == NodeGameplayTagsConditional::GetStaticType())
		{
			GenerateGameplayTags_Conditional(Result, Options, static_cast<const NodeGameplayTagsConditional*>(Untyped.get()));
		}
		else if (Untyped->GetType() == NodeGameplayTagsSwitch::GetStaticType())
		{
			GenerateGameplayTags_Switch(Result, Options, static_cast<const NodeGameplayTagsSwitch*>(Untyped.get()));
		}
		else if (Untyped->GetType() == NodeGameplayTagsAppend::GetStaticType())
		{
			GenerateGameplayTags_Append(Result, Options, static_cast<const NodeGameplayTagsAppend*>(Untyped.get()));
		}
		else
		{
			check(false);
		}

		Result = GeneratedGameplayTags.FindOrAdd(Key, Result);
	}


	void CodeGenerator::GenerateGameplayTags_Constant(FGameplayTagsGenerationResult& Result, const FGenericGenerationOptions& Options, const NodeGameplayTagsConstant* Node)
	{
		Ptr<ASTOpConstantGameplayTags> Op = new ASTOpConstantGameplayTags();
		Op->Value = Node->Value;
		Result.op = Op;
	}


	void CodeGenerator::GenerateGameplayTags_Parameter(FGameplayTagsGenerationResult& Result, const FGenericGenerationOptions& Options, const NodeGameplayTagsParameter* Node)
	{
		Ptr<ASTOpParameter> Op;

		{
			UE::TUniqueLock Lock(FirstPass.ParameterNodes.Mutex);
			if (Ptr<ASTOpParameter>* Found = FirstPass.ParameterNodes.GenericParametersCache.Find(Node))
			{
				Op = *Found;
			}
			else
			{
				FParameterDesc Parameter;
				Parameter.Name = Node->Name;
				const bool bParseOk = FGuid::Parse(Node->UID, Parameter.UID);
				check(bParseOk);
				Parameter.Type = EParameterType::GameplayTags;
				Parameter.DefaultValue.Set<FParamGameplayTagsType>(Node->DefaultValue);

				Op = new ASTOpParameter();
				Op->Type = EOpType::GT_PARAMETER;
				Op->Parameter = Parameter;

				FirstPass.ParameterNodes.GenericParametersCache.Add(Node, Op);
			}
		}

		Result.op = Op;
	}


	void CodeGenerator::GenerateGameplayTags_Conditional(FGameplayTagsGenerationResult& Result, const FGenericGenerationOptions& Options, const NodeGameplayTagsConditional* Node)
	{
		Ptr<ASTOpConditional> Op = new ASTOpConditional();
		Op->type = EOpType::GT_CONDITIONAL;

		if (Node->Condition)
		{
			FBoolGenerationResult ConditionResult;
			GenerateBool(ConditionResult, Options, Node->Condition);
			Op->condition = ConditionResult.op;
		}
		else
		{
			// This argument is required
			Op->condition = GenerateMissingBoolCode(TEXT("Conditional Condition"), true, Node->GetMessageContext());
		}

		check(Op->condition);

		if (Node->True)
		{
			FGameplayTagsGenerationResult OptionResult;
			GenerateGameplayTags(OptionResult, Options, Node->True);
			Op->yes = OptionResult.op;
		}

		if (Node->False)
		{
			FGameplayTagsGenerationResult OptionResult;
			GenerateGameplayTags(OptionResult, Options, Node->False);
			Op->no = OptionResult.op;
		}

		Result.op = Op;
	}


	void CodeGenerator::GenerateGameplayTags_Switch(FGameplayTagsGenerationResult& Result, const FGenericGenerationOptions& Options, const NodeGameplayTagsSwitch* Node)
	{
		if (Node->Options.IsEmpty())
		{
			Result = FGameplayTagsGenerationResult();
			return;
		}

		Ptr<ASTOpSwitch> Op = new ASTOpSwitch();
		Op->Type = EOpType::GT_SWITCH;

		if (Node->Parameter)
		{
			FScalarGenerationResult ParameterResult;
			GenerateScalar(ParameterResult, Options, Node->Parameter.get());
			Op->Variable = ParameterResult.op;
		}
		else
		{
			// This argument is required
			Op->Variable = GenerateMissingScalarCode(TEXT("Switch variable"), 0.0f, Node->GetMessageContext());
		}

		Op->Cases.Reserve(Node->Options.Num());
		for (int32 OptionIndex = 0; OptionIndex < Node->Options.Num(); ++OptionIndex)
		{
			Ptr<ASTOp> Branch = nullptr;

			if (Node->Options[OptionIndex])
			{
				FGameplayTagsGenerationResult OptionResult;
				GenerateGameplayTags(OptionResult, Options, Node->Options[OptionIndex]);
				Branch = OptionResult.op;
			}

			// An unconnected option is kept as a null branch, so the case indices stay aligned with the
			// enum values the selector produces.
			Op->Cases.Emplace(OptionIndex, Op, Branch);
		}

		Result.op = Op;
	}


	void CodeGenerator::GenerateGameplayTags_Append(FGameplayTagsGenerationResult& Result, const FGenericGenerationOptions& Options, const NodeGameplayTagsAppend* Node)
	{
		Ptr<ASTOp> LastOp;

		for (const Ptr<NodeGameplayTags>& Input : Node->Inputs)
		{
			FGameplayTagsGenerationResult InputResult;
			GenerateGameplayTags(InputResult, Options, Input);
			if (!InputResult.op)
			{
				continue;
			}

			if (!LastOp)
			{
				LastOp = InputResult.op;
				continue;
			}

			Ptr<ASTOpGameplayTagsAppend> AppendOp = new ASTOpGameplayTagsAppend();
			AppendOp->A = LastOp;
			AppendOp->B = InputResult.op;
			LastOp = AppendOp;
		}

		Result.op = LastOp;
	}
}
