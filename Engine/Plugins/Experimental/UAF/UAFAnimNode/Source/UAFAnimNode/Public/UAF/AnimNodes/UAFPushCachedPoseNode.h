// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimOps/UAFPushCachedPoseAnimOp.h"

#include "UAFPushCachedPoseNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Anim node that reads a cached pose by name and pushes it onto the eval stack.
	// The pose must have been cached earlier in the same eval pass with the same name.
	USTRUCT(DisplayName = "Push Cached Pose")
	struct FUAFPushCachedPoseNodeDesc : public FUAFAnimNodeDesc
	{
		GENERATED_BODY()

		// Name of the cached pose to read in and push onto the eval stack.
		// This will not be updated at runtime but re-uses the value set at construction time.
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FBindableName CachedPoseName;

		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};
	
	class FUAFPushCachedPoseNode : public FUAFAnimNode
	{
	public:
		UE_API FUAFPushCachedPoseNode(FUAFAnimGraphUpdateContext& Context, const FUAFPushCachedPoseNodeDesc& InDesc);

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		FUAFPushCachedPoseAnimOp PushCachedPoseAnimOp;
	};
}

#undef UE_API
