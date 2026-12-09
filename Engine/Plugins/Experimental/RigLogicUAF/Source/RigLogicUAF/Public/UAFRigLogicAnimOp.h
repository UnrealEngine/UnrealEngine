// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "RigLogicInstanceData.h"

#include "RigResidency.h"

#include "UAFRigLogicAnimOp.generated.h"

class FRigInstance;
struct FSharedRigRuntimeContext;

/**
 * FUAFRigLogicAnimOp
 * An AnimOp that runs RigLogic on its input pose.
 * Consumes one input from the evaluation stack (the input pose/curves), runs the RigLogic evaluation pipeline, and pushes the modified result back.
 * Uses FRigLogicInstanceData from a pool for cached bone/driver mappings. The RigInstance is owned by this AnimOp (one per evaluation context).
 */
USTRUCT()
struct FUAFRigLogicAnimOp : public UE::UAF::FUAFAnimOp
{
	GENERATED_BODY()
	UAF_DECLARE_ANIMOP(FUAFRigLogicAnimOp)

	FUAFRigLogicAnimOp();

	// FUAFAnimOp impl
	virtual void EvaluateValues(UE::UAF::FUAFAnimOpValueEvaluator& Evaluator) override;

	static constexpr uint16 ATTR_COUNT_PER_JOINT = 10;

	/** Set the LOD threshold. LODs beyond this value skip RigLogic evaluation. INDEX_NONE = always evaluate. */
	void SetLODThreshold(int32 InLODThreshold) { LODThreshold = InLODThreshold; }

private:
	bool BindToSnapshot(const UE::UAF::FUAFAnimOpValueEvaluator& Evaluator, const TSharedRef<FSharedRigRuntimeContext>& Context);
	void ReleaseRuntimeBinding();

	// Declaration order matters (members destroy in reverse): RigInstance holds a raw FRigLogic* into
	// BoundRigRuntimeContext, and the claim must release while the snapshot is still pinned.
	TSharedPtr<FSharedRigRuntimeContext> BoundRigRuntimeContext;
	TWeakObjectPtr<const USkeletalMesh> BoundMesh;
	TSharedPtr<UE::UAF::FRigLogicInstanceData> InstanceData;
	TSharedPtr<FRigInstance> RigInstance;
	FRigResidencyClaim ResidencyClaim;

	/** Max LOD level at which RigLogic is evaluated. INDEX_NONE = always evaluate. */
	int32 LODThreshold = INDEX_NONE;
};
