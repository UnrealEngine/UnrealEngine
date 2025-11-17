// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuT/ASTOpAddOverrideMaterial.h"

#include "MuR/ModelPrivate.h"
#include "MuT/CodeOptimiser.h"


namespace UE::Mutable::Private
{
	ASTOpAddOverrideMaterial::ASTOpAddOverrideMaterial() :
		Instance(this),
		Material(this)
	{
	}


	ASTOpAddOverrideMaterial::~ASTOpAddOverrideMaterial()
	{
		// Explicit call needed to avoid recursive destruction
		RemoveChildren();
	}


	EOpType ASTOpAddOverrideMaterial::GetOpType() const
	{
		return EOpType::IN_ADDOVERRIDEMATERIAL;
	}


	bool ASTOpAddOverrideMaterial::IsEqual(const ASTOp& OtherUntyped) const
	{
		if (OtherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpAddOverrideMaterial* Other = static_cast<const ASTOpAddOverrideMaterial*>(&OtherUntyped);
			return Instance == Other->Instance &&
				Material == Other->Material &&
				SlotName == Other->SlotName;
		}

		return false;
	}

	
	uint64 ASTOpAddOverrideMaterial::Hash() const
	{
		uint32 Result = GetTypeHash(static_cast<uint32>(GetOpType()));
		
		Result = HashCombine(Result, PointerHash(Instance.child().get()));
		Result = HashCombine(Result, PointerHash(Material.child().get()));
		Result = HashCombine(Result, GetTypeHash(SlotName));
		
		return Result;
	}
	

	Ptr<ASTOp> ASTOpAddOverrideMaterial::Clone(MapChildFuncRef MapChild) const
	{
		Ptr<ASTOpAddOverrideMaterial> NewInstance = new ASTOpAddOverrideMaterial();

		NewInstance->Instance = MapChild(Instance.child());
		NewInstance->Material = MapChild(Material.child());
		NewInstance->SlotName = SlotName;

		return NewInstance;
	}
	

	void ASTOpAddOverrideMaterial::ForEachChild(const TFunctionRef<void(ASTChild&)> Func)
	{
		Func(Instance);
		Func(Material);
	}
	

	void ASTOpAddOverrideMaterial::Link(FProgram& Program, FLinkerOptions*)
	{
		// Already linked?
		if (linkedAddress)
		{
			return;
		}

		OP::InstanceAddOverrideMaterialArgs Args;
		FMemory::Memzero(Args);

		if (Instance)
		{
			Args.Instance = Instance->linkedAddress;
		}

		if (Material)
		{
			Args.Material = Material->linkedAddress;
			
			// Find out relevant parameters. \todo: this may be optimised by reusing partial
			// values in a LINK_CONTEXT or similar
			SubtreeRelevantParametersVisitorAST Visitor;
			Visitor.Run(Material.child());
			
			TArray<uint16> Params;
			for (const FString& ParameterName : Visitor.Parameters)
			{
				for (int32 Index = 0; Index < Program.Parameters.Num(); ++Index)
				{
					const FParameterDesc& Param = Program.Parameters[Index];
					if (Param.Name == ParameterName)
					{
						Params.Add(uint16(Index));
						break;
					}
				}
			}

			Params.Sort();

			int32 It = Program.ParameterLists.Find(Params);

			if (It != INDEX_NONE)
			{
				Program.RelevantParameterList.Add(Material->linkedAddress, It);
			}
			else
			{
				Program.RelevantParameterList.Add(Material->linkedAddress, Program.ParameterLists.Num());
				Program.ParameterLists.Add(Params);
			}
		}
		
		Args.SlotName = Program.AddConstant(SlotName.ToString());

		linkedAddress = (OP::ADDRESS)Program.OpAddress.Num();
		Program.OpAddress.Add((uint32_t)Program.ByteCode.Num());
		AppendCode(Program.ByteCode, GetOpType());
		AppendCode(Program.ByteCode, Args);
	}
}
