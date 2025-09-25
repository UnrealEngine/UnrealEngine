// Copyright Epic Games, Inc. All Rights Reserved.

#include "Factory/UAFSimpleSystemBuilder.h"

#include "Factory/SystemBuilderContext.h"
#include "UAFAssetInstanceComponent.h"
#include "Hash/xxhash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSimpleSystemBuilder)

bool FUAFSimpleSystemBuilder::Build(UE::UAF::FSystemBuilderContext& InContext) const
{
	using namespace UE::UAF;

	InContext.ComponentStructs.Reserve(ComponentStructs.Num());
	for (const TInstancedStruct<FUAFAssetInstanceComponent>& ComponentStruct : ComponentStructs)
	{
		InContext.ComponentStructs.Add(ComponentStruct.GetScriptStruct());
	}
	
	InContext.VariableStructs.Reserve(VariablesStructs.Num());
	for (const FInstancedStruct& VariablesStruct : VariablesStructs)
	{
		InContext.VariableStructs.Add(VariablesStruct.GetScriptStruct());
	}

	return true;
}

void FUAFSimpleSystemBuilder::AddComponentInstancedStruct(TInstancedStruct<FUAFAssetInstanceComponent>&& InInstancedStruct)
{
	using namespace UE::UAF;

	auto FindExistingStruct = [&InInstancedStruct](const TInstancedStruct<FUAFAssetInstanceComponent>& InExistingStruct)
	{
		return InInstancedStruct.GetScriptStruct() == InExistingStruct.GetScriptStruct();
	};

	if (TInstancedStruct<FUAFAssetInstanceComponent>* ExistingStruct = ComponentStructs.FindByPredicate(FindExistingStruct))
	{
		*ExistingStruct = InInstancedStruct;
	}
	else
	{
		ComponentStructs.Emplace(MoveTemp(InInstancedStruct));
	}

	InvalidateKey();
}

void FUAFSimpleSystemBuilder::AddComponentStructView(TConstStructView<FUAFAssetInstanceComponent> InStructView)
{
	using namespace UE::UAF;

	auto FindExistingStruct = [&InStructView](const TInstancedStruct<FUAFAssetInstanceComponent>& InExistingStruct)
	{
		return InStructView.GetScriptStruct() == InExistingStruct.GetScriptStruct();
	};

	if (TInstancedStruct<FUAFAssetInstanceComponent>* ExistingStruct = ComponentStructs.FindByPredicate(FindExistingStruct))
	{
		*ExistingStruct = InStructView;
	}
	else
	{
		ComponentStructs.Emplace(InStructView);
	}

	InvalidateKey();
}

void FUAFSimpleSystemBuilder::AddVariablesInstancedStruct(FInstancedStruct&& InInstancedStruct)
{
	using namespace UE::UAF;

	auto FindExistingStruct = [&InInstancedStruct](const FInstancedStruct& InExistingStruct)
	{
		return InInstancedStruct.GetScriptStruct() == InExistingStruct.GetScriptStruct();
	};

	if (FInstancedStruct* ExistingStruct = VariablesStructs.FindByPredicate(FindExistingStruct))
	{
		*ExistingStruct = InInstancedStruct;
	}
	else
	{
		VariablesStructs.Emplace(MoveTemp(InInstancedStruct));
	}

	InvalidateKey();
}

void FUAFSimpleSystemBuilder::AddVariablesStructView(FConstStructView InStructView)
{
	using namespace UE::UAF;

	auto FindExistingStruct = [&InStructView](const FInstancedStruct& InExistingStruct)
	{
		return InStructView.GetScriptStruct() == InExistingStruct.GetScriptStruct();
	};

	if (FInstancedStruct* ExistingStruct = VariablesStructs.FindByPredicate(FindExistingStruct))
	{
		*ExistingStruct = InStructView;
	}
	else
	{
		VariablesStructs.Emplace(InStructView);
	}

	InvalidateKey();
}

uint64 FUAFSimpleSystemBuilder::RecalculateKey() const
{
	FXxHash64Builder Hash;

	const int32 NumComponents = ComponentStructs.Num();
	Hash.Update(&NumComponents, sizeof(NumComponents));
	for (const TInstancedStruct<FUAFAssetInstanceComponent>& ComponentStruct : ComponentStructs)
	{
		const UScriptStruct* Struct = ComponentStruct.GetScriptStruct();
		Hash.Update(&Struct, sizeof(Struct));
	}

	const int32 NumVariables = VariablesStructs.Num();
	Hash.Update(&NumVariables, sizeof(NumVariables));
	for (const FInstancedStruct& VariablesStruct : VariablesStructs)
	{
		const UScriptStruct* Struct = VariablesStruct.GetScriptStruct();
		Hash.Update(&Struct, sizeof(Struct));
	}

	return Hash.Finalize().Hash;
}
