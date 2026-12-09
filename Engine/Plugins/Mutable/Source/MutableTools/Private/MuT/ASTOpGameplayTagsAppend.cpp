// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuT/ASTOpGameplayTagsAppend.h"

#include "MuR/Model.h"


namespace UE::Mutable::Private
{
	ASTOpGameplayTagsAppend::ASTOpGameplayTagsAppend() :
		A(this),
		B(this)
	{
	}


	ASTOpGameplayTagsAppend::~ASTOpGameplayTagsAppend()
	{
		// Explicit call needed to avoid recursive destruction
		ASTOp::RemoveChildren();
	}


	uint32 ASTOpGameplayTagsAppend::Hash() const
	{
		uint32 Result = GetTypeHash(GetOpType());
		Result = HashCombineFast(Result, GetTypeHash(A));
		Result = HashCombineFast(Result, GetTypeHash(B));
		return Result;
	}


	void ASTOpGameplayTagsAppend::ForEachChild(const TFunctionRef<void(ASTChild&)> Func)
	{
		Func(A);
		Func(B);
	}


	bool ASTOpGameplayTagsAppend::IsEqual(const ASTOp& OtherUntyped) const
	{
		if (OtherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpGameplayTagsAppend* Other = static_cast<const ASTOpGameplayTagsAppend*>(&OtherUntyped);
			return A == Other->A && B == Other->B;
		}

		return false;
	}


	Ptr<ASTOp> ASTOpGameplayTagsAppend::Clone(MapChildFuncRef MapChild) const
	{
		Ptr<ASTOpGameplayTagsAppend> New = new ASTOpGameplayTagsAppend();
		New->A = MapChild(A.child());
		New->B = MapChild(B.child());
		return New;
	}


	void ASTOpGameplayTagsAppend::Link(FProgram& Program, FLinkerOptions*)
	{
		if (LinkedAddress)
		{
			return;
		}

		FOperation::FGameplayTagsAppendArgs Args;
		FMemory::Memzero(Args);

		if (A)
		{
			Args.A = A->LinkedAddress;
		}

		if (B)
		{
			Args.B = B->LinkedAddress;
		}

		++Program.NumOps;
		LinkedAddress = MakeProgramAddress(GetOpType(), Program.ByteCode.Num());

		AppendCode(Program.ByteCode, GetOpType());
		AppendCode(Program.ByteCode, Args);
	}
}
