// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BindableValue/UAFBindableTypes.h"
#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimOps/UAFBlendTwoPerValueAnimOp.h"
#include "UAF/BlendMask/UAFBlendMask.h"

#include "UAFBlendLayerNode.generated.h"

#define UE_API UAFANIMNODE_API

class UUAFBlendMask;

namespace UE::UAF
{
	USTRUCT(DisplayName = "Blend Layer")
	struct FUAFBlendLayerNodeDesc : public FUAFAnimNodeDesc
	{
		GENERATED_BODY()

		// The global weight of the layer input.
		UPROPERTY(EditAnywhere, Category = "NodeData")
		FBindableFloat LayerNodeWeight = 1.0f;

		UPROPERTY(EditAnywhere, Category = "NodeData")
		FUAFAnimNodeDescEx BaseNode;

		UPROPERTY(EditAnywhere, Category = "NodeData")
		FUAFAnimNodeDescEx LayerNode;
		
		UPROPERTY(EditAnywhere, Category = "NodeData")
		FBindableObject BlendMask = FBindableObject(UUAFBlendMask::StaticClass());
		
		UPROPERTY(EditAnywhere, Category = "NodeData")
		EAlphaBlendOption BlendOption = UE::Anim::DefaultBlendOption;

		// FUAFAnimNodeDesc impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};
	
	// BlendLayer Instance
	struct FUAFBlendLayerNode : public FUAFAnimNode
	{
		UE_API explicit FUAFBlendLayerNode(FUAFAnimGraphUpdateContext& Context, const TNonNullPtr<const FUAFBlendLayerNodeDesc> InData);

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		
	#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
    #endif

	private:
		static constexpr int32 BaseChildIndex = 0;
	
		const FUAFBlendLayerNodeDesc* Data = nullptr;
		
		FUAFBlendTwoPerValueAnimOp AnimOp;
	};
}

#undef UE_API