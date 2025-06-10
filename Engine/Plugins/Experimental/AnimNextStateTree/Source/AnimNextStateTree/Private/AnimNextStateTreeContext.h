// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimStateTreeTrait.h"
#include "StructUtils/InstancedStruct.h"

#include "AnimNextStateTreeContext.generated.h"

namespace UE::AnimNext
{
struct FTraitBinding;
struct FExecutionContext;
struct FStateTreeTrait;
}

class UAnimNextAnimationGraph;
struct FAlphaBlendArgs;
struct FAnimNextFactoryParams;

USTRUCT()
struct FAnimNextStateTreeTraitContext
{	
	GENERATED_BODY()
	
	friend UE::AnimNext::FStateTreeTrait;
	friend UE::AnimNext::FStateTreeTrait::FInstanceData;

	FAnimNextStateTreeTraitContext() = default;

	FAnimNextStateTreeTraitContext(UE::AnimNext::FExecutionContext& InContext, const UE::AnimNext::FTraitBinding& InBinding)
		: Context(&InContext)
		, Binding(&InBinding)
	{}

	bool PushAssetOntoBlendStack(TNonNullPtr<UObject> InAsset, const FAlphaBlendArgs& InBlendArguments, const FAnimNextFactoryParams& InFactoryParams) const;
	float QueryPlaybackRatio(TNonNullPtr<UObject> InAsset) const;
	FAnimNextGraphInstance& GetGraphInstance() const;

	UE::AnimNext::FExecutionContext& GetContext() const
	{
		check(Context != nullptr);
		return *Context;
	}

	const UE::AnimNext::FTraitBinding& GetBinding() const
	{
		check(Binding != nullptr);
		return *Binding;
	}

private:
	UE::AnimNext::FExecutionContext* Context = nullptr;
	const UE::AnimNext::FTraitBinding* Binding = nullptr;
};

