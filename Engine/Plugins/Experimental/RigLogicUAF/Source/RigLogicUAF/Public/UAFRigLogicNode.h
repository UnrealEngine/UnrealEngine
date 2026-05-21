// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAFRigLogicAnimOp.h"

#include "UAFRigLogicNode.generated.h"

/**
 * FUAFRigLogicNodeDesc
 * Shared/serializable data for the RigLogic anim node.
 */
USTRUCT(DisplayName = "RigLogic")
struct FUAFRigLogicNodeDesc : public UE::UAF::FUAFModifierAnimNodeDesc
{
	GENERATED_BODY()

	/**
	 * Max LOD level at which RigLogic is evaluated.
	 * For example, threshold of 2 means evaluation happens for LOD 0, 1, and 2. LOD 3+ will skip RigLogic evaluation.
	 * Setting to -1 will always evaluate (no LOD cutoff).
	 */
	UPROPERTY(EditAnywhere, Category = RigLogic)
	int32 LODThreshold = INDEX_NONE;

	// FUAFAnimNodeData impl
	virtual UE::UAF::FUAFAnimNodePtr CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const override;
};

namespace UE::UAF
{
	/**
	 * FUAFRigLogicNode
	 * A modifier AnimNode that runs RigLogic on its input child's output pose.
	 */
	struct FUAFRigLogicNode : public FUAFModifierAnimNode
	{
		explicit FUAFRigLogicNode(FUAFAnimGraphUpdateContext& Context, const FUAFRigLogicNodeDesc& InData);

#if UAF_TRACE_ENABLED
		virtual FString GetDebugName() const override;
		virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		/** The AnimOp that performs the actual RigLogic evaluation. */
		FUAFRigLogicAnimOp RigLogicOp;
	};
} // namespace UE::UAF
