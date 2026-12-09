// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuT/ASTOpAddGameplayTags.h"

#include "HAL/PlatformMath.h"
#include "MuR/Model.h"
#include "MuT/CodeOptimiser.h"


namespace UE::Mutable::Private
{
	ASTOpAddGameplayTags::ASTOpAddGameplayTags() :
		Instance(this),
		GameplayTags(this)
	{
	}


	ASTOpAddGameplayTags::~ASTOpAddGameplayTags()
	{
		RemoveChildren();
	}


	EOpType ASTOpAddGameplayTags::GetOpType() const
	{
		return Type;
	}


	bool ASTOpAddGameplayTags::IsEqual(const ASTOp& OtherUntyped) const
	{
		if (OtherUntyped.GetOpType() == GetOpType())
		{
			const ASTOpAddGameplayTags* Other = static_cast<const ASTOpAddGameplayTags*>(&OtherUntyped);
			return Instance == Other->Instance && GameplayTags == Other->GameplayTags;
		}

		return false;
	}


	uint32 ASTOpAddGameplayTags::Hash() const
	{
		uint32 Result = GetTypeHash(GetOpType());

		Result = HashCombineFast(Result, GetTypeHash(Instance));
		Result = HashCombineFast(Result, GetTypeHash(GameplayTags));

		return Result;
	}


	Ptr<ASTOp> ASTOpAddGameplayTags::Clone(MapChildFuncRef MapChild) const
	{
		Ptr<ASTOpAddGameplayTags> New = new ASTOpAddGameplayTags();

		New->Instance = MapChild(Instance.child());
		New->GameplayTags = MapChild(GameplayTags.child());

		return New;
	}


	void ASTOpAddGameplayTags::ForEachChild(const TFunctionRef<void(ASTChild&)> Func)
	{
		Func(Instance);
		Func(GameplayTags);
	}


	void ASTOpAddGameplayTags::Link(FProgram& Program, FLinkerOptions*)
	{
		if (LinkedAddress)
		{
			return;
		}

		FOperation::InstanceAddArgs Args;
		FMemory::Memzero(Args);

		if (Instance)
		{
			Args.instance = Instance->LinkedAddress;
		}

		if (GameplayTags)
		{
			Args.value = GameplayTags->LinkedAddress;

			// The parameters the tags depend on make up the key of FGameplayTagsId.
			SubtreeResourceRelevantParametersVisitorAST Visitor;
			Visitor.Run(GameplayTags.child());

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
				Program.RelevantParameterList.Add(GameplayTags->LinkedAddress, It);
			}
			else
			{
				Program.RelevantParameterList.Add(GameplayTags->LinkedAddress, Program.ParameterLists.Num());
				Program.ParameterLists.Add(Params);
			}
		}

		++Program.NumOps;
		LinkedAddress = MakeProgramAddress(GetOpType(), Program.ByteCode.Num());

		AppendCode(Program.ByteCode, GetOpType());
		AppendCode(Program.ByteCode, Args);
	}
}
