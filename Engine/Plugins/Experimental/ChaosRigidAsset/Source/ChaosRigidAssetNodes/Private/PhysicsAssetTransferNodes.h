// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoneSelection.h"
#include "Dataflow/DataflowFunctionProperty.h"
#include "Generators/BoneGeometryGenerators.h"
#include "PhysicsAssetDataflowState.h"
#include "RigidAssetBoneMapping.h"
#include "RigidDataflowNode.h"

#include "PhysicsAssetTransferNodes.generated.h"

class UPhysicsAsset;
class USkeletalMesh;

namespace UE::Dataflow
{
	void RegisterPhysicsAssetTransferNodes();
}

/** How the shapes of the source bodies are brought over */
UENUM()
enum class ERigidAssetShapeTransfer : uint8
{
	/** Copy the source shapes, keeping their types */
	Replicate,
	/** Only use the source to know which bones get a body and what their properties are, the shapes are built by the generator */
	Regenerate
};

/** How the size of the replicated shapes is adapted to the target */
UENUM()
enum class ERigidAssetSizeAdaptation : uint8
{
	/** Keep the source sizes */
	None,
	/** Scale along the bone by the bone length ratio, and across the bone by the skeleton size ratio */
	BoneLength,
	/** Scale along and across the bone by the ratio of the vertices skinned to the source and target bones */
	SkinnedVertices
};

/** How the replicated shapes are oriented on the target bones */
UENUM()
enum class ERigidAssetShapeAlignment : uint8
{
	/** Keep the source ref pose orientation, swung to follow the target bone direction (works across bone axis conventions) */
	BoneDirection,
	/** Copy the source bone space transforms as is (only when both skeletons use the same bone axis convention) */
	BoneSpace
};

/** How the mass of a body is adapted */
UENUM()
enum class ERigidAssetMassTransfer : uint8
{
	/** Keep the source mass */
	Keep,
	/** Scale an overridden mass by the shape volume ratio */
	ScaleWithVolume,
	/** Remove any mass override so that the mass is computed from the shapes and material density */
	FromDensity
};

/** What to do with source bodies on bones that are not matched to any target bone */
UENUM()
enum class ERigidAssetUnmatchedBody : uint8
{
	Drop,
	/** Add the shapes to the body of the closest matched ancestor */
	MergeIntoAncestor
};

/** How the constraint frames are placed on the target */
UENUM()
enum class ERigidAssetConstraintFrames : uint8
{
	/** Move the source child frame like the body shapes, then place the parent frame with the same rotation offset as in the source */
	Align,
	/** Keep the source child frame in bone space and place the parent frame with the same rotation offset as in the source */
	KeepChildFrame
};

/** How angular limits are adapted when a chain is resampled to a different number of bones */
UENUM()
enum class ERigidAssetChainLimits : uint8
{
	/** Every target joint gets the source joint limits */
	PerJoint,
	/** Scale the limits so the whole chain keeps the same range of motion */
	PreserveChainTotal
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
* Match the bones of the target skeleton to the bones of a source physics asset
* The mapping is used by the Transfer Bodies and Transfer Constraints nodes
*/
USTRUCT()
struct FDataflowMakeRigidAssetBoneMapping : public FRigidDataflowNode
{
	GENERATED_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowMakeRigidAssetBoneMapping, "Make Physics Asset Bone Mapping", "PhysicsAsset", "Physics Asset Bone Mapping Match Retarget Skeleton")

public:

	FDataflowMakeRigidAssetBoneMapping(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	/** Target state, provides the target skeleton and mesh */
	UPROPERTY(meta = (DataflowInput))
	FPhysicsAssetDataflowState State;

	/** Physics asset to transfer from */
	UPROPERTY(EditAnywhere, Category = Source, meta = (DataflowInput))
	TObjectPtr<UPhysicsAsset> SourcePhysicsAsset = nullptr;

	/** Optional mesh for the source physics asset, uses the physics asset preview mesh when not set */
	UPROPERTY(EditAnywhere, Category = Source, meta = (DataflowInput))
	TObjectPtr<USkeletalMesh> SourceMesh = nullptr;

	UPROPERTY(EditAnywhere, Category = Matching, meta = (ShowOnlyInnerProperties))
	FRigidAssetBoneMatchSettings MatchSettings;

	/** Copy the current matches into the overrides so they can be edited by hand */
	UPROPERTY(EditAnywhere, Category = Matching)
	FDataflowFunctionProperty FreezeToOverrides;

	UPROPERTY(meta = (DataflowOutput))
	FRigidAssetBoneMapping Mapping;

	/** List of matched and unmatched bones */
	UPROPERTY(meta = (DataflowOutput))
	FString Report;

	void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	void OnFreezeToOverrides(UE::Dataflow::FContext& Context);
	FRigidAssetBoneMapping ComputeMapping(UE::Dataflow::FContext& Context) const;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
* Create bodies on the target bones from the bodies of a source physics asset
* Uses the connected bone mapping, or matches the bones with its own settings when no mapping is connected
*/
USTRUCT()
struct FDataflowTransferRigidAssetBodies : public FRigidDataflowNode
{
	GENERATED_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowTransferRigidAssetBodies, "Transfer Physics Asset Bodies", "PhysicsAsset", "Physics Asset Transfer Bodies Shapes Copy Retarget Skeleton")

public:

	FDataflowTransferRigidAssetBodies(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "State"))
	FPhysicsAssetDataflowState State;

	/** Optional bone mapping, when not connected the bones are matched using the source physics asset and the match settings below */
	UPROPERTY(meta = (DataflowInput))
	FRigidAssetBoneMapping Mapping;

	/** Physics asset to transfer from, only used when no mapping is connected */
	UPROPERTY(EditAnywhere, Category = Source, meta = (DataflowInput))
	TObjectPtr<UPhysicsAsset> SourcePhysicsAsset = nullptr;

	/** Only used when no mapping is connected */
	UPROPERTY(EditAnywhere, Category = Matching)
	FRigidAssetBoneMatchSettings MatchSettings;

	/** Optional selection restricting the target bones that receive a body */
	UPROPERTY(meta = (DataflowInput))
	FRigidAssetBoneSelection Selection;

	/** Generator used by the Regenerate shape mode */
	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UBoneGeometryGenerator> Generator;

	UPROPERTY(EditAnywhere, Category = Shapes)
	ERigidAssetShapeTransfer ShapeTransfer = ERigidAssetShapeTransfer::Replicate;

	UPROPERTY(EditAnywhere, Category = Shapes, meta = (EditCondition = "ShapeTransfer == ERigidAssetShapeTransfer::Replicate", EditConditionHides))
	ERigidAssetShapeAlignment Alignment = ERigidAssetShapeAlignment::BoneDirection;

	UPROPERTY(EditAnywhere, Category = Shapes, meta = (EditCondition = "ShapeTransfer == ERigidAssetShapeTransfer::Replicate", EditConditionHides))
	ERigidAssetSizeAdaptation SizeAdaptation = ERigidAssetSizeAdaptation::BoneLength;

	/** Scale across the bones by the skeleton size ratio rather than the bone length ratio, avoids fat bodies on long bones */
	UPROPERTY(EditAnywhere, Category = Shapes, meta = (EditCondition = "ShapeTransfer == ERigidAssetShapeTransfer::Replicate && SizeAdaptation == ERigidAssetSizeAdaptation::BoneLength", EditConditionHides))
	bool bUniformRadialScale = true;

	/** Source mesh LOD used to measure the skinned vertices */
	UPROPERTY(EditAnywhere, Category = Shapes, meta = (ClampMin = 0, EditCondition = "ShapeTransfer == ERigidAssetShapeTransfer::Replicate && SizeAdaptation == ERigidAssetSizeAdaptation::SkinnedVertices", EditConditionHides))
	int32 SourceLod = 0;

	/** Target mesh LOD used to measure the skinned vertices */
	UPROPERTY(EditAnywhere, Category = Shapes, meta = (ClampMin = 0, EditCondition = "ShapeTransfer == ERigidAssetShapeTransfer::Replicate && SizeAdaptation == ERigidAssetSizeAdaptation::SkinnedVertices", EditConditionHides))
	int32 TargetLod = 0;

	/** Blend the shapes of the two closest source bodies for target bones of resampled chains, uses the closest one when the shapes are not compatible */
	UPROPERTY(EditAnywhere, Category = Shapes, meta = (EditCondition = "ShapeTransfer == ERigidAssetShapeTransfer::Replicate", EditConditionHides))
	bool bBlendChainShapes = true;

	UPROPERTY(EditAnywhere, Category = Bodies)
	ERigidAssetUnmatchedBody UnmatchedSourceBodies = ERigidAssetUnmatchedBody::MergeIntoAncestor;

	UPROPERTY(EditAnywhere, Category = Bodies)
	ERigidAssetMassTransfer Mass = ERigidAssetMassTransfer::ScaleWithVolume;

	/** Replace the bodies already in the state, otherwise only bones without a body receive one */
	UPROPERTY(EditAnywhere, Category = Bodies)
	bool bReplaceExistingBodies = true;

	/**
	 * Disable collision between the new bodies whose source bodies do not collide in the source asset
	 * a source pair is applied to every target body made from either source,
	 * and the pairs of an unmatched body are applied to the body its shapes were merged into, so the merged shapes keep their exclusions
	 */
	UPROPERTY(EditAnywhere, Category = Bodies)
	bool bTransferDisabledCollisions = true;

	void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

	// the new bodies are UObjects, creating them on a worker thread would leave them flagged as async and never collected
	virtual bool EvaluateOnGameThreadOnly() const override
	{
		return true;
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
* Create constraints between the target bodies from the constraints of a source physics asset
* Each target body gets the constraint of its source bone, connected to the closest target ancestor that has a body
*/
USTRUCT()
struct FDataflowTransferRigidAssetConstraints : public FRigidDataflowNode
{
	GENERATED_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowTransferRigidAssetConstraints, "Transfer Physics Asset Constraints", "PhysicsAsset", "Physics Asset Transfer Constraints Joints Limits Copy Retarget Skeleton")

public:

	FDataflowTransferRigidAssetConstraints(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "State"))
	FPhysicsAssetDataflowState State;

	/** Optional bone mapping, when not connected the bones are matched using the source physics asset and the match settings below */
	UPROPERTY(meta = (DataflowInput))
	FRigidAssetBoneMapping Mapping;

	/** Physics asset to transfer from, only used when no mapping is connected */
	UPROPERTY(EditAnywhere, Category = Source, meta = (DataflowInput))
	TObjectPtr<UPhysicsAsset> SourcePhysicsAsset = nullptr;

	/** Only used when no mapping is connected */
	UPROPERTY(EditAnywhere, Category = Matching)
	FRigidAssetBoneMatchSettings MatchSettings;

	UPROPERTY(EditAnywhere, Category = Constraints)
	ERigidAssetConstraintFrames Frames = ERigidAssetConstraintFrames::Align;

	UPROPERTY(EditAnywhere, Category = Constraints)
	ERigidAssetChainLimits ChainLimits = ERigidAssetChainLimits::PreserveChainTotal;

	/** Blend the limits of the two closest source constraints for target bones of resampled chains */
	UPROPERTY(EditAnywhere, Category = Constraints)
	bool bBlendChainLimits = true;

	/** Replace the constraints already in the state on the same bones, otherwise these bones are skipped */
	UPROPERTY(EditAnywhere, Category = Constraints)
	bool bReplaceExistingConstraints = true;

	void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

	// the new constraints are UObjects, creating them on a worker thread would leave them flagged as async and never collected
	virtual bool EvaluateOnGameThreadOnly() const override
	{
		return true;
	}
};
