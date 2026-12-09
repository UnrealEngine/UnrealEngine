// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuT/ASTOpConstantGameplayTags.h"

#include "MuR/Model.h"


namespace UE::Mutable::Private
{
	bool ASTOpConstantGameplayTags::IsEqual(const ASTOp& OtherUntyped) const
	{
		if (OtherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpConstantGameplayTags* Other = static_cast<const ASTOpConstantGameplayTags*>(&OtherUntyped);
			return Value == Other->Value;
		}

		return false;
	}


	Ptr<ASTOp> ASTOpConstantGameplayTags::Clone(MapChildFuncRef MapChild) const
	{
		Ptr<ASTOpConstantGameplayTags> New = new ASTOpConstantGameplayTags();
		New->Value = Value;
		return New;
	}


	uint32 ASTOpConstantGameplayTags::Hash() const
	{
		uint32 Result = GetTypeHash(GetOpType());
		Result = HashCombineFast(Result, GetTypeHash(Value));
		return Result;
	}


	void ASTOpConstantGameplayTags::Link(FProgram& Program, FLinkerOptions*)
	{
		if (LinkedAddress)
		{
			return;
		}

		FOperation::FGameplayTagsConstantArgs Args;
		FMemory::Memzero(Args);
		Args.TagNames = Program.AddConstant(Value.GetTagNames());

		++Program.NumOps;
		LinkedAddress = MakeProgramAddress(GetOpType(), Program.ByteCode.Num());

		AppendCode(Program.ByteCode, GetOpType());
		AppendCode(Program.ByteCode, Args);
	}
}
