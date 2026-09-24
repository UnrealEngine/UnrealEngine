// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimOpCore/UAFAnimOpArrayView.h"
#include "UAF/AnimOps/UAFDuplicatePoseAnimOp.h"
#include "UAF/AnimOps/UAFMakeDynamicAdditiveAnimOp.h"
#include "UAF/AnimOps/UAFPopAndCachePoseAnimOp.h"
#include "UAF/AnimOps/UAFPushCachedPoseAnimOp.h"
#include "UAF/AnimOps/UAFSwapPoseAnimOp.h"

#include "UAFMakeAndCacheAdditivePoseNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Which role a specific pose should be used for when creating a dynamic additive animation.
	UENUM()
	enum class EUAFMakeDynamicAdditivePoseRole : uint8
	{
		Source,
		Base,
	};

	// Anim node that builds an additive pose (source - base) from the current pose against
	// a previously cached base pose, and stores the result as a new cached pose.
	// Removes the source pose from the eval stack unless bKeepPoseOnStack is set to true.
	USTRUCT(DisplayName = "Make And Cache Additive Pose")
	struct FUAFMakeAndCacheAdditivePoseNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		// Name to store the resulting additive cached pose under.
		// This will not be updated at runtime but re-uses the value set at construction time.
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FBindableName AdditiveCachedPoseName;

		// Determines if the provided Cached Pose should be used as source or base when creating the dynamic additive.
		UPROPERTY(EditAnywhere, Category = Properties)
		EUAFMakeDynamicAdditivePoseRole CachedPoseMakeAdditiveRole = EUAFMakeDynamicAdditivePoseRole::Base;

		// Name of the cached pose to use.
		// This will not be updated at runtime but re-uses the value set at construction time.
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FBindableName CachedPoseName;

		// If true, the additive is computed in mesh space instead of local space.
		UPROPERTY(EditAnywhere, Category = Properties)
		bool bCreateMeshSpaceAdditive = false;

		// If true, ensures that a copy of the pose that is already on the eval stack remains available on the stack.
		UPROPERTY(EditAnywhere, Category = Properties)
		bool bKeepPoseOnStack = false;

		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	class FUAFMakeAndCacheAdditivePoseNode : public FUAFModifierAnimNode
	{
	public:
		UE_API FUAFMakeAndCacheAdditivePoseNode(FUAFAnimGraphUpdateContext& Context, const FUAFMakeAndCacheAdditivePoseNodeDesc& InDesc);

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		// Duplicates the pose on the stack so it remains on the stack after the additive is built and cached.
		// Only included in the chain when bKeepPoseOnStack is true.
		FUAFDuplicatePoseAnimOp DuplicateSourceAnimOp;
		// Pushes the pre-cached pose onto the stack.
		FUAFPushCachedPoseAnimOp PushCachedPoseAnimOp;
		// Swaps the top two entries based if the cached pose should act as source or base.
		// MakeDynamicAdditive expects the Source on top of the stack (n) and Base one below that (n-1)
		FUAFSwapPoseAnimOp SwapBaseAndSourceAnimOp;
		// Builds the dynamic additive (source - base), consuming both inputs and producing the additive on the stack.
		FUAFMakeDynamicAdditiveAnimOp MakeDynamicAdditiveAnimOp;
		// Pops the additive off the stack and stores it in the cache under the desc's additive name.
		FUAFPopAndCachePoseAnimOp CacheAdditivePoseAnimOp;

		// Chain dispatched as a single post-anim-op
		TArray<FUAFAnimOp*> MakeAndCacheAnimOps;
		FUAFAnimOpArrayView MakeAndCacheAdditiveAnimOpsView;
	};
}

#undef UE_API
