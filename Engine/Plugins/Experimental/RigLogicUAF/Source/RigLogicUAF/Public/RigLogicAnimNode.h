// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeData.h"
#include "RigLogicAnimOp.h"

#include "RigLogicAnimNode.generated.h"

/**
 * FRigLogicAnimNodeData
 * Shared/serializable data for the RigLogic anim node.
 */
USTRUCT(DisplayName = "RigLogic")
struct FRigLogicAnimNodeData : public UE::UAF::FUAFModifierAnimNodeData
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
	 * FRigLogicAnimNode
	 * A modifier AnimNode that runs RigLogic on its input child's output pose.
	 */
	struct FRigLogicAnimNode : public FUAFModifierAnimNode
	{
		explicit FRigLogicAnimNode(FUAFAnimGraphUpdateContext& Context, const FRigLogicAnimNodeData& InData);

#if UAF_TRACE_ENABLED
		virtual FString GetDebugName() const override;
		virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		/** The AnimOp that performs the actual RigLogic evaluation. */
		FRigLogicAnimOp RigLogicOp;
	};
} // namespace UE::UAF
