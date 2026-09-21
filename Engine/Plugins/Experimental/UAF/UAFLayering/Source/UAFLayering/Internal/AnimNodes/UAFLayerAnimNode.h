// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IUAFLayerNode.h"
#include "UAFLayeringCommonTypes.h"
#include "UAFLayerNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFBlendOutModifierNode.h"
#include "UAF/AnimOps/UAFApplyAdditiveAnimOp.h"
#include "UAF/AnimOps/UAFBlendTwoAnimOp.h"
#include "UAF/AnimOps/UAFPopPoseAnimOp.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimOps/UAFBlendTwoPerValueAnimOp.h"

#include "UAFLayerAnimNode.generated.h"

#define UE_API UAFLAYERING_API

namespace UE::UAF::Layering
{
	USTRUCT(DisplayName = "Default Layer", meta = (Hidden))
	struct FUAFDefaultLayerNodeDesc : public FUAFLayerNodeDesc
	{
		GENERATED_BODY()
		
		// The name of this layer 
		UPROPERTY(EditAnywhere, Category = Properties)
		FName LayerName = NAME_None;
		
		// Which blend type this layer is performing between its own content and the previous layers output 
		UPROPERTY(EditAnywhere, Category = Properties)
		EUAFLayerBlendMode BlendMode = EUAFLayerBlendMode::Blend;

		// Properties that drive this layers behavior 
		UPROPERTY(EditAnywhere, Category = Properties)
		FUAFLayerProperties LayerProperties; 
		
		UPROPERTY(EditAnywhere, Category = Properties)
		FUAFAnimNodeDescEx Content;
		
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	// Base class for layer nodes within a layer stack. Each layer node wraps a single content child node.
	// It is expected to consume the previous layers output and blend it together with the output of its own child node.
	// Lifecycle is managed by the owning FUAFLayerStackNode, and it is not advised to use this node standalone.
	// A layer fades away when it gets disabled, so it marks its content as blending out while that happens.
	class FUAFLayerNode : public FUAFBlendOutModifierNode, public IUAFLayerNode
	{
	public:
		UE_API FUAFLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc);
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		
		UE_API virtual void ResetBlendState() override;
		UE_API virtual bool IsFullyBlendedOut() const override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif
		
	protected:
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if DO_CHECK
		UE_API virtual uint32 ValidateAnimOps(uint32 NumAnimOpInputs) override;
#endif

	protected:
		// Layer description for this layer
		const FUAFDefaultLayerNodeDesc& LayerDesc;
		
		// Instance data for this layers blend (discrete blend when a layer gets enabled/disabled)
		// Keeps track of things like the effective layer weight to use, the active alpha blend, blend times etc
		FUAFLayerBlendData LayerBlendInstanceData;
	};
	
	// A layer node that performs a simple two-way blend between its child nodes output and the topmost entry on the eval stack
	class FUAFBlendLayerNode : public FUAFLayerNode
	{
	public:
		UE_API FUAFBlendLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc);
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);
		
	protected:
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;
	
	private:
		FUAFBlendTwoAnimOp BlendOp;
	};
	
	// A layer node that performs a per value blend between its child nodes output and the topmost entry on the eval stack
	class FUAFBlendPerValueLayerNode : public FUAFLayerNode
	{
	public:
		UE_API FUAFBlendPerValueLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc);
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);
		
	protected:
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;
		
	private:
		FUAFBlendTwoPerValueAnimOp BlendOp;
	};
	
	// A layer node that applies the output of its child node as an additive to the topmost entry on the eval stack  
	class FUAFAdditiveLayerNode : public FUAFLayerNode
	{
	public:
		UE_API FUAFAdditiveLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc);
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);
		
	protected:
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;
		
	private:
		FUAFApplyAdditiveAnimOp AdditiveOp;
	};
}

#undef UE_API
