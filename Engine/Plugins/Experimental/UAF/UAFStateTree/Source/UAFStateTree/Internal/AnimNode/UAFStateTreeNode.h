// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AnimNextStateTree.h"
#include "StateTreeExecutionContext.h"
#include "StateTreeLinker.h"

#include "UAFAssetInstance.h"
#include "UAF/UAFAssetData.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UAF/AnimNodes/UAFBlendStackNode.h"

#include "UAFStateTreeNode.generated.h"

namespace UE::UAF::StateTree
{
	
struct FUAFStateTreeNodeDesc;

// Anim Node for playing a State tree
class FUAFStateTreeNode : public FUAFBlendStackNode
{
public:
	FUAFStateTreeNode(FUAFAnimGraphUpdateContext& Context, const UAnimNextStateTree* InAsset);
	~FUAFStateTreeNode();

	UAFSTATETREE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
	UAFSTATETREE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;
	UAFSTATETREE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);
	UAFSTATETREE_API void BlendTo(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc* NodeDesc,
						 const FUAFTransitionDesc* TransitionBlend);

	UAFSTATETREE_API void BlendTo(FUAFAnimGraphUpdateContext& Context, TConstStructView<FUAFGraphFactoryAsset> AssetData, FUAFTransitionDesc* TransitionBlend = nullptr);

#if UAF_TRACE_ENABLED
		virtual FString GetDebugName() const override;
		virtual UStruct* GetDebugStruct() const override;
#endif

private:

	TObjectPtr<const UAnimNextStateTree> Asset = nullptr;
	TObjectPtr<const UStateTree> StateTree = nullptr;
	FStateTreeInstanceData InstanceData;
	FStateTreeExecutionContext::FExternalGlobalParameters StateTreeExternalParameters;

	// Holds the state tree asset's Local/Internal variables
	FUAFAssetInstance AssetInstance;
};

USTRUCT(DisplayName = "State Tree")
struct FUAFStateTreeNodeDesc : public FUAFAnimNodeDesc
#if CPP
, public IUAFAnimNodeDescHasAsset
#endif
{
	GENERATED_BODY()
	
	UAFSTATETREE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	UAFSTATETREE_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack) override;

	// HasAsset interface
	virtual UObject* GetAsset() const override
	{
		return StateTree;
	}

	virtual FName GetAssetPropertyName() const override
	{
		return GET_MEMBER_NAME_CHECKED(FUAFStateTreeNodeDesc, StateTree);
	}

	const UStateTree* GetStateTree() const
	{
		return StateTree ? StateTree->StateTree : nullptr;
	}

	void SetStateTree(UAnimNextStateTree* InStateTree)
	{
		StateTree = InStateTree;
	}

private:

	// State tree to play. Edited via the FUAFAnimNodeDescEx asset selector, which hides this property in-place
	// (see GetAssetPropertyName).
	UPROPERTY(EditAnywhere, Category = Properties)
	TObjectPtr<UAnimNextStateTree> StateTree;
};
	
}