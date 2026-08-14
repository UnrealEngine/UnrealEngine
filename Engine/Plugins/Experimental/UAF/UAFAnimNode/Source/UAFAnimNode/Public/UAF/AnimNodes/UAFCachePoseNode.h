// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimOpCore/UAFAnimOpArrayView.h"
#include "UAF/AnimOps/UAFCachePoseAnimOp.h"
#include "UAF/AnimOps/UAFPushCachedPoseAnimOp.h"

#include "UAFCachePoseNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Anim node that caches the current pose under a name so it can be read back later in the same eval pass.
	// Per default, removes the cached pose from the eval stack unless bPushBackOntoStack is true.
	USTRUCT(DisplayName = "Cache Pose")
	struct FUAFCachePoseNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		// Name to store the cached pose under.
		// This will not be updated at runtime but re-uses the value set at construction time.
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FBindableName CachedPoseName;

		// If true, keeps the source pose available downstream by pushing it back onto the stack after caching.
		UPROPERTY(EditAnywhere, Category = Properties)
		bool bPushBackOntoStack = false;

		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	class FUAFCachePoseNode : public FUAFModifierAnimNode
	{
	public:
		UE_API FUAFCachePoseNode(FUAFAnimGraphUpdateContext& Context, const FUAFCachePoseNodeDesc& InDesc);

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		// Caches the source pose under the desc's name.
		FUAFCachePoseAnimOp CachePoseAnimOp;
		// Pushes the cached pose back onto the stack. Only included when bPushBackOntoStack is true.
		FUAFPushCachedPoseAnimOp PushCachedPoseAnimOp;

		TArray<FUAFAnimOp*> CachePoseOps;
		FUAFAnimOpArrayView CachePoseAnimOpsView;
	};
}

#undef UE_API
