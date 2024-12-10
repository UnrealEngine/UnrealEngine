// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuT/ASTOpParameter.h"

#include "HAL/PlatformMath.h"
#include "Misc/AssertionMacros.h"
#include "MuR/ModelPrivate.h"
#include "MuR/Parameters.h"
#include "MuR/RefCounted.h"
#include "MuR/Types.h"


namespace mu
{


	ASTOpParameter::~ASTOpParameter()
	{
		// Explicit call needed to avoid recursive destruction
		ASTOp::RemoveChildren();
	}


	void ASTOpParameter::ForEachChild(const TFunctionRef<void(ASTChild&)> f)
	{
		for (FRangeData& c : Ranges)
		{
			f(c.rangeSize);
		}
	}


	bool ASTOpParameter::IsEqual(const ASTOp& OtherUntyped) const
	{
		if (OtherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpParameter* Other = static_cast<const ASTOpParameter*>(&OtherUntyped);
			return Type == Other->Type &&
				Parameter == Other->Parameter &&
				Ranges == Other->Ranges;
		}
		return false;
	}


	mu::Ptr<ASTOp> ASTOpParameter::Clone(MapChildFuncRef MapChild) const
	{
		Ptr<ASTOpParameter> n = new ASTOpParameter();
		n->Type = Type;
		n->Parameter = Parameter;
		for (const auto& c : Ranges)
		{
			n->Ranges.Emplace(n.get(), MapChild(c.rangeSize.child()), c.rangeName, c.rangeUID);
		}
		return n;
	}


	EOpType ASTOpParameter::GetOpType() const 
	{ 
		return Type; 
	}


	uint64 ASTOpParameter::Hash() const
	{
		uint64 res = std::hash<uint64>()(uint64(Type));
		hash_combine(res, Parameter.Type);
		hash_combine(res, Parameter.Name.Len());
		return res;
	}


	void ASTOpParameter::Assert()
	{
		ASTOp::Assert();
	}


	void ASTOpParameter::Link(FProgram& Program, FLinkerOptions*)
	{
		// Already linked?
		if (!linkedAddress)
		{
			OP::ParameterArgs args;
			FMemory::Memzero(&args, sizeof(args));

			LinkedParameterIndex = Program.Parameters.Find(Parameter);

			// If this fails, it means an ASTOpParameter was created at code generation time, but not registered into the
			// parameters map in the CodeGenerator_FirstPass.
			check(LinkedParameterIndex != INDEX_NONE);

			args.variable = (OP::ADDRESS)LinkedParameterIndex;

			for (const auto& d : Ranges)
			{
				OP::ADDRESS sizeAt = 0;
				uint16 rangeId = 0;
				LinkRange(Program, d, sizeAt, rangeId);
				Program.Parameters[LinkedParameterIndex].Ranges.Add(rangeId);
			}

			linkedAddress = (OP::ADDRESS)Program.OpAddress.Num();

			Program.OpAddress.Add((uint32)Program.ByteCode.Num());
			AppendCode(Program.ByteCode, Type);
			AppendCode(Program.ByteCode, args);
		}
	}


	int ASTOpParameter::EvaluateInt(ASTOpList& facts, bool& unknown) const
	{
		unknown = true;

		// Check the facts, in case we have the value for our parameter.
		for (const auto& f : facts)
		{
			if (f->GetOpType() == EOpType::BO_EQUAL_INT_CONST)
			{
				const auto typedFact = static_cast<const ASTOpFixed*>(f.get());
				auto value = typedFact->children[typedFact->op.args.BoolEqualScalarConst.value].child();
				if (value.get() == this)
				{
					unknown = false;
					return typedFact->op.args.BoolEqualScalarConst.constant;
				}
				else
				{
					// We could try something more if it was an expression and it had the parameter
					// somewhere in it.
				}
			}
		}

		return 0;
	}


	ASTOp::FBoolEvalResult ASTOpParameter::EvaluateBool(ASTOpList& /*facts*/, FEvaluateBoolCache*) const
	{
		check(Type == EOpType::BO_PARAMETER);
		return BET_UNKNOWN;
	}


	FImageDesc ASTOpParameter::GetImageDesc(bool, FGetImageDescContext*) const
	{
		check(Type == EOpType::IM_PARAMETER);
		return FImageDesc();
	}


	bool ASTOpParameter::IsColourConstant(FVector4f&) const
	{
		return false;
	}

}
