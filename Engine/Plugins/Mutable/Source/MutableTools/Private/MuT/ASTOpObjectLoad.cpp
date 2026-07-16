// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuT/ASTOpObjectLoad.h"

#include "MuR/Model.h"
#include "MuR/Types.h"


namespace UE::Mutable::Private
{
	ASTOpObjectLoad::~ASTOpObjectLoad()
	{
		// Explicit call needed to avoid recursive destruction
		ASTOp::RemoveChildren();
	}

	bool ASTOpObjectLoad::IsEqual(const ASTOp& OtherUntyped) const
	{
		if (OtherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpObjectLoad* Other = static_cast<const ASTOpObjectLoad*>(&OtherUntyped);
			return ObjectId == Other->ObjectId;
		}

		return false;
	}

	void ASTOpObjectLoad::ForEachChild(const TFunctionRef<void(ASTChild&)>)
	{
	}

	UE::Mutable::Private::Ptr<ASTOp> ASTOpObjectLoad::Clone(MapChildFuncRef MapChild) const
	{
		Ptr<ASTOpObjectLoad> New = new ASTOpObjectLoad();
		New->ObjectId = ObjectId;

		return New;
	}

	EOpType ASTOpObjectLoad::GetOpType() const 
	{ 
		return EOpType::OBJ_LOAD;
	}

	uint32 ASTOpObjectLoad::Hash() const
	{
		uint32 Result = GetTypeHash(GetOpType());
		Result = HashCombineFast(Result, GetTypeHash(ObjectId));

		return Result;
	}

	void ASTOpObjectLoad::Assert()
	{
		ASTOp::Assert();
	}

	void ASTOpObjectLoad::Link(FProgram& Program, FLinkerOptions*)
	{
		// Already linked?
		if (!LinkedAddress)
		{
			FOperation::FObjectLoadArgs Args;
			FMemory::Memzero(Args);

			Args.ObjectID = ObjectId;

			++Program.NumOps;
			LinkedAddress = MakeProgramAddress(GetOpType(), Program.ByteCode.Num());

			AppendCode(Program.ByteCode, GetOpType());
			AppendCode(Program.ByteCode, Args);
		}
	}
}
