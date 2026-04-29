// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeData.h"
#include "UAF/AnimOps/UAFBlendTwoAnimOp.h"
#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDataEx.h"

#include "UAFTwoWayBlendNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// TwoWayBlend Anim Node blends between two anim nodes continuously based on a float
	USTRUCT(DisplayName = "Two Way Blend")
	struct FUAFTwoWayBlendDesc : public FUAFAnimNodeData
	{
		GENERATED_BODY()

		// Child Node to play when Alpha is 0.0
		UPROPERTY(EditAnywhere, Category = "Node")
		FUAFAnimNodeDataEx A;
		
		// Child Node to play when Alpha is 1.0
		UPROPERTY(EditAnywhere, Category = "Node")
		FUAFAnimNodeDataEx B;

		// Weight to use to blend between A and B (0: A 1: B)
		UPROPERTY(EditAnywhere, Category = "Node")
		FBindableFloat Alpha;

		// FUAFAnimNodeData impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};


	// TwoWayBlend Instance
	class FUAFTwoWayBlendNode : public FUAFAnimNode
	{
	public:
		UE_API FUAFTwoWayBlendNode(FUAFAnimGraphUpdateContext& Context, const FUAFTwoWayBlendDesc& InData);
		
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		
#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif
	
	protected:
		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
	
	private:
		static constexpr int32 ChildAIndex = 0;
		static constexpr int32 ChildBIndex = 1;
		
		FUAFAnimNodePtr CreateChild(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeData* ChildData) const;

		const FUAFTwoWayBlendDesc& Desc;
		FUAFBlendTwoAnimOp BlendAnimOp;
		float AlphaValue = 0.0f;
	};
}

#undef UE_API
