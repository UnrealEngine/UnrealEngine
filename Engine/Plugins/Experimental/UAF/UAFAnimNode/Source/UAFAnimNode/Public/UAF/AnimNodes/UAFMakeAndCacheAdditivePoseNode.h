// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimOpCore/UAFAnimOpArrayView.h"
#include "UAF/AnimOps/UAFCachePoseAnimOp.h"
#include "UAF/AnimOps/UAFDuplicatePoseAnimOp.h"
#include "UAF/AnimOps/UAFMakeDynamicAdditiveAnimOp.h"
#include "UAF/AnimOps/UAFPushCachedPoseAnimOp.h"
#include "UAF/AnimOps/UAFSwapPoseAnimOp.h"

#include "UAFMakeAndCacheAdditivePoseNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Anim node that builds an additive pose (source - base) from the current pose against
	// a previously cached base pose, and stores the result as a new cached pose.
	// Removes the source pose from the eval stack unless bKeepSourceOnStack is set to true.
	USTRUCT(DisplayName = "Make And Cache Additive Pose")
	struct FUAFMakeAndCacheAdditivePoseNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		// Name to store the resulting additive cached pose under.
		// This will not be updated at runtime but re-uses the value set at construction time. 
		UPROPERTY(EditAnywhere, Category = Properties)
		FBindableName AdditiveCachedPoseName;

		// Name of the existing cached pose used as the base for the additive.
		// This will not be updated at runtime but re-uses the value set at construction time. 
		UPROPERTY(EditAnywhere, Category = Properties)
		FBindableName BaseCachedPoseName;
		
		// If true, the additive is computed in mesh space instead of local space.
		UPROPERTY(EditAnywhere, Category = Properties)
		bool bCreateMeshSpaceAdditive = false;

		// If true, ensures that a copy of the source pose remains available on the eval stack.
		UPROPERTY(EditAnywhere, Category = Properties)
		bool bKeepSourceOnStack = false;

		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	class FUAFMakeAndCacheAdditivePoseNode : public FUAFModifierAnimNode
	{
	public:
		UE_API FUAFMakeAndCacheAdditivePoseNode(FUAFAnimGraphUpdateContext& Context, const FUAFMakeAndCacheAdditivePoseNodeDesc& InDesc);

	private:
		// Duplicates the source pose so it remains on the stack after the additive is built and cached.
		// Only included in the chain when bKeepSourceOnStack is true.
		FUAFDuplicatePoseAnimOp DuplicateSourceAnimOp;
		// Pushes the cached base pose onto the stack.
		FUAFPushCachedPoseAnimOp PushCachedBaseAnimOp;
		// Swaps the top two entries so the source sits on top of the base, as make additive expects.
		FUAFSwapPoseAnimOp SwapBaseAndSourceAnimOp;
		// Builds the dynamic additive (source - base), consuming both inputs and producing the additive on the stack.
		FUAFMakeDynamicAdditiveAnimOp MakeDynamicAdditiveAnimOp;
		// Pops the additive off the stack and stores it in the cache under the desc's additive name.
		FUAFCachePoseAnimOp CacheAdditivePoseAnimOp;

		// Chain dispatched as a single post-anim-op
		TArray<FUAFAnimOp*> MakeAndCacheAnimOps;
		FUAFAnimOpArrayView MakeAndCacheAdditiveAnimOpsView;
	};
}

#undef UE_API
