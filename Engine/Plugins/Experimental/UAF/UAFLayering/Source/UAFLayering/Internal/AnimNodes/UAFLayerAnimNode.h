// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IUAFLayerNode.h"
#include "UAFLayeringCommonTypes.h"
#include "UAFLayerNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeData.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimOps/UAFApplyAdditiveAnimOp.h"
#include "UAF/AnimOps/UAFBlendTwoAnimOp.h"
#include "AnimOps/UAFCachePoseAnimOp.h"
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
		UPROPERTY(EditAnywhere, Category = Layering)
		FName LayerName = NAME_None;
		
		// Which blend type this layer is performing between its own content and the previous layers output 
		UPROPERTY(EditAnywhere, Category = Layering)
		EUAFLayerBlendMode BlendMode = EUAFLayerBlendMode::Blend;

		// Properties that drive this layers behavior 
		UPROPERTY(EditAnywhere, Category = Layering)
		FUAFLayerProperties LayerProperties; 
		
		// The anim node desc representing the content of this layer 
		UPROPERTY(EditAnywhere, Category = Layering)
		TInstancedStruct<FUAFAnimNodeData> ContentNodeDesc;
		
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	// Base class for layer nodes within a layer stack. Each layer node wraps a single content child node.
	// It is expected to consume the previous layers output and blend it together with the output of its own child node. 
	// Lifecycle is managed by the owning FUAFLayerStackAnimNode, and it is not advised to use this node standalone.
	class FUAFLayerAnimNode : public FUAFModifierAnimNode, public IUAFLayerNode
	{
	public:
		UE_API FUAFLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData);
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		
		UE_API virtual void ResetBlendState() override;
		UE_API virtual bool IsFullyBlendedOut() const override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	protected:
		// Layer description for this layer 
		const FUAFDefaultLayerNodeDesc& LayerDesc;
		
		// Instance data for this layers blend (discrete blend when a layer gets enabled/disabled)
		// Keeps track of things like the effective layer weight to use, the active alpha blend, blend times etc
		FUAFLayerBlendData LayerBlendInstanceData;
	};
	
	// A layer node that performs a simple two-way blend between its child nodes output and the topmost entry on the eval stack
	class FUAFBlendLayerAnimNode : public FUAFLayerAnimNode
	{
	public:
		UE_API FUAFBlendLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData);
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);
		
	private:
		FUAFBlendTwoAnimOp BlendOp;
	};
	
	// A layer node that performs a per value blend between its child nodes output and the topmost entry on the eval stack
	class FUAFBlendPerValueLayerAnimNode : public FUAFLayerAnimNode
	{
	public:
		UE_API FUAFBlendPerValueLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData);
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);
		
	private:
		FUAFBlendTwoPerValueAnimOp BlendOp;
	};
	
	// A layer node that applies the output of its child node as an additive to the topmost entry on the eval stack  
	class FUAFAdditiveLayerAnimNode : public FUAFLayerAnimNode
	{
	public:
		UE_API FUAFAdditiveLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData);
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);
		
	private:
		FUAFApplyAdditiveAnimOp AdditiveOp;
	};
	
	// A layer node that caches its child nodes output and does not blend it together with previous inputs 
	// TODO: Caching not implemented yet, so it just pops the topmost entry of the eval stack 
	class FUAFCacheOnlyLayerAnimNode : public FUAFLayerAnimNode
	{
	public:
		UE_API FUAFCacheOnlyLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData);
	
	private:
		FUAFCachePoseAnimOp CacheAnimOp;
	};
}

#undef UE_API
