// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuT/ASTOpAddLOD.h"

#include "HAL/PlatformMath.h"
#include "MuR/Model.h"
#include "MuR/RefCounted.h"


namespace UE::Mutable::Private
{


	//-------------------------------------------------------------------------------------------------
	//-------------------------------------------------------------------------------------------------
	//-------------------------------------------------------------------------------------------------
	ASTOpAddLOD::ASTOpAddLOD()
	{
	}


	ASTOpAddLOD::~ASTOpAddLOD()
	{
		// Explicit call needed to avoid recursive destruction
		ASTOp::RemoveChildren();
	}


	bool ASTOpAddLOD::IsEqual(const ASTOp& otherUntyped) const
	{
		if (otherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpAddLOD* other = static_cast<const ASTOpAddLOD*>(&otherUntyped);
			return lods == other->lods;
		}
		return false;
	}


	uint32 ASTOpAddLOD::Hash() const
	{
		uint32 Result = GetTypeHash(GetOpType());

		for (auto& Child : lods)
		{
			Result = HashCombineFast(Result, GetTypeHash(Child));
		}
		
		return Result;
	}


	UE::Mutable::Private::Ptr<ASTOp> ASTOpAddLOD::Clone(MapChildFuncRef mapChild) const
	{
		Ptr<ASTOpAddLOD> n = new ASTOpAddLOD();
		for (auto& c : lods)
		{
			n->lods.Emplace(n, mapChild(c.child()));
		}
		return n;
	}


	void ASTOpAddLOD::ForEachChild(const TFunctionRef<void(ASTChild&)> f)
	{
		for (auto& l : lods)
		{
			f(l);
		}
	}


	void ASTOpAddLOD::Link(FProgram& Program, FLinkerOptions*)
	{
		// Already linked?
		if (!LinkedAddress)
		{
			check(Program.ByteCode.Num() < FOperation::MaxAddressByteCodeOffset);
			LinkedAddress = MakeProgramAddress(GetOpType(), (FOperation::ADDRESS)Program.ByteCode.Num());

			// Calculate LODCount mimicking previous behaviour.
			// It may be better to leave null LODs if they are null in the AST.
			uint8 LODCount = 0;
			for (const ASTChild& LOD : lods)
			{
				FOperation::ADDRESS LODAddress = 0;
				if (LOD)
				{
					++LODCount;
					check(LODCount < 255);
					if (LODCount == 255)
					{
						break;
					}
				}
			}

			++Program.NumOps;
			AppendCode(Program.ByteCode, GetOpType()); 
			AppendCode(Program.ByteCode, LODCount);

			for (const ASTChild& LOD : lods)
			{
				FOperation::ADDRESS LODAddress = 0;
				if (LOD)
				{
					LODAddress = LOD->LinkedAddress;

					AppendCode(Program.ByteCode, LODAddress);
					
					if (LODCount == 255)
					{
						break;
					}
				}
			}
		}
	}

}
