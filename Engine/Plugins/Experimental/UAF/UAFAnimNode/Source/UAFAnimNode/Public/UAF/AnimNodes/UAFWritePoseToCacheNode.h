// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimOpCore/UAFAnimOpArrayView.h"
#include "UAF/AnimOps/UAFPopAndCachePoseAnimOp.h"
#include "UAF/AnimOps/UAFPushCachedPoseAnimOp.h"

#include "UAFWritePoseToCacheNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Anim node that caches the current pose under a name so it can be read back later in the same eval pass.
	USTRUCT(DisplayName = "Write Pose To Cache")
	struct FUAFWritePoseToCacheNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		// Name to store the cached pose under.
		// This will not be updated at runtime but re-uses the value set at construction time.
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FBindableName CachedPoseName;

		// If true, keeps the source pose available downstream by pushing a reference to the cached pose onto the stack after caching.
		// Hidden from editor, as manually created node trees always will need to keep the pose available downstream.
		UPROPERTY()
		bool bAutoPushCachedPoseReference = true;

		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	class FUAFWritePoseToCacheNode : public FUAFModifierAnimNode
	{
	public:
		UE_API FUAFWritePoseToCacheNode(FUAFAnimGraphUpdateContext& Context, const FUAFWritePoseToCacheNodeDesc& InDesc);

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		// Caches the source pose under the desc's name.
		FUAFPopAndCachePoseAnimOp CachePoseAnimOp;
		// Pushes the cached pose back onto the stack. Only included when bAutoPushCachedPoseReference is true.
		FUAFPushCachedPoseAnimOp PushCachedPoseAnimOp;

		TArray<FUAFAnimOp*> CachePoseOps;
		FUAFAnimOpArrayView CachePoseAnimOpsView;
	};
}

#undef UE_API
