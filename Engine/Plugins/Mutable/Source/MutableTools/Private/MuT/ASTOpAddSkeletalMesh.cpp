// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuT/ASTOpAddSkeletalMesh.h"

#include "HAL/PlatformMath.h"
#include "MuR/ModelPrivate.h"
#include "MuT/CodeOptimiser.h"


namespace UE::Mutable::Private
{
	ASTOpAddSkeletalMesh::ASTOpAddSkeletalMesh() :
		Instance(this),
		SkeletalMesh(this)
	{
	}


	ASTOpAddSkeletalMesh::~ASTOpAddSkeletalMesh()
	{
		RemoveChildren();
	}

	bool ASTOpAddSkeletalMesh::IsEqual(const ASTOp& OtherUntyped) const
	{
		if (OtherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpAddSkeletalMesh* Other = static_cast<const ASTOpAddSkeletalMesh*>(&OtherUntyped);
			return Instance == Other->Instance && SkeletalMesh == Other->SkeletalMesh;
		}

		return false;
	}

		
	uint64 ASTOpAddSkeletalMesh::Hash() const
	{
		uint64 Result = std::hash<void*>()(Instance.child().get());
		
		hash_combine(Result, SkeletalMesh.child().get());
		
		return Result;
	}

		
	Ptr<ASTOp> ASTOpAddSkeletalMesh::Clone(MapChildFuncRef MapChild) const
	{
		Ptr<ASTOpAddSkeletalMesh> New = new ASTOpAddSkeletalMesh();

		New->Instance = MapChild(Instance.child());
		New->SkeletalMesh = MapChild(SkeletalMesh.child());

		return New;
	}

	void ASTOpAddSkeletalMesh::ForEachChild(const TFunctionRef<void(ASTChild&)> Func)
	{
		Func(Instance);
		Func(SkeletalMesh);
	}
		

	void ASTOpAddSkeletalMesh::Link(FProgram& Program, FLinkerOptions*)
	{
		if (linkedAddress)
		{
			return;
		}

		OP::InstanceAddArgs Args;
		FMemory::Memzero(Args);

		if (Instance)
		{
			Args.instance = Instance->linkedAddress;
		}

		if (SkeletalMesh)
		{
			Args.value = SkeletalMesh->linkedAddress;

			SubtreeRelevantParametersVisitorAST Visitor;
			Visitor.Run(SkeletalMesh.child());

			TArray<uint16> Params;
			for (const FString& ParameterName : Visitor.Parameters)
			{
				for (int32 Index = 0; Index < Program.Parameters.Num(); ++Index)
				{
					const FParameterDesc& ParameterDesc = Program.Parameters[Index];
					if (ParameterDesc.Name == ParameterName)
					{
						Params.Add(static_cast<uint16>(Index));
						break;
					}
				}
			}

			Params.Sort();

			int32 It = Program.ParameterLists.Find(Params);

			if (It != INDEX_NONE)
			{
				Program.RelevantParameterList.Add(SkeletalMesh->linkedAddress, It);
			}
			else
			{
				Program.RelevantParameterList.Add(SkeletalMesh->linkedAddress, Program.ParameterLists.Num());
				Program.ParameterLists.Add(Params);
			}
		}
		
		linkedAddress = static_cast<OP::ADDRESS>(Program.OpAddress.Num());
		Program.OpAddress.Add(static_cast<uint32_t>(Program.ByteCode.Num()));
		AppendCode(Program.ByteCode, GetOpType());
		AppendCode(Program.ByteCode, Args);
	}
}
