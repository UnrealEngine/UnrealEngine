// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuT/ASTOpBoolIsParameterNull.h"
#include "MuT/ASTOpConstantBool.h"

#include "MuR/Model.h"

namespace UE::Mutable::Private
{

	ASTOpBoolIsParameterNull::ASTOpBoolIsParameterNull()
		: Parameter(this)
	{
	}


	ASTOpBoolIsParameterNull::~ASTOpBoolIsParameterNull()
	{
		// Explicit call needed to avoid recursive destruction
		ASTOp::RemoveChildren();
	}


	bool ASTOpBoolIsParameterNull::IsEqual(const ASTOp& OtherUntyped) const
	{
		if (OtherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpBoolIsParameterNull* Other = static_cast<const ASTOpBoolIsParameterNull*>(&OtherUntyped);
			const bool bAreEqual = Parameter == Other->Parameter;
			return bAreEqual;
		}
		return false;
	}


	uint32 ASTOpBoolIsParameterNull::Hash() const
	{
		uint32 Result = GetTypeHash(GetOpType());
		
		Result = HashCombineFast(Result, GetTypeHash(Parameter));
		
		return Result;
	}


	Ptr<ASTOp> ASTOpBoolIsParameterNull::Clone(MapChildFuncRef MapChild) const
	{
		Ptr<ASTOpBoolIsParameterNull> New = new ASTOpBoolIsParameterNull();
		New->Parameter =  MapChild(Parameter.child());
		return New;
	}
	

	void ASTOpBoolIsParameterNull::Link(FProgram& Program, FLinkerOptions*)
	{
		// Already linked?
		if (!LinkedAddress)
		{
			FOperation::BoolIsParameterNullArgs Args;
			FMemory::Memzero(Args);
			
			if (Parameter)
			{
				Args.Parameter = Parameter->LinkedAddress;
			}
			
			++Program.NumOps;
			LinkedAddress = MakeProgramAddress(GetOpType(), Program.ByteCode.Num());

			AppendCode(Program.ByteCode, GetOpType());
			AppendCode(Program.ByteCode, Args);
		}
	}
	

	void ASTOpBoolIsParameterNull::ForEachChild(const TFunctionRef<void(ASTChild&)> Func)
	{
		Func(Parameter);
	}
	

	ASTOp::FBoolEvalResult ASTOpBoolIsParameterNull::EvaluateBool(ASTOpList& Facts, FEvaluateBoolCache* Cache) const
	{
        return BET_UNKNOWN;
	}
}
