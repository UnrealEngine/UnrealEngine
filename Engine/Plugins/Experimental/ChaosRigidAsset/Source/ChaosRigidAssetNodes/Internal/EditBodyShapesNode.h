// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Dataflow/DataflowToolNode.h"
#include "PhysicsAssetDataflowState.h"
#include "RigidAssetShapeOverride.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include "EditBodyShapesNode.generated.h"

namespace UE::Dataflow
{
	void RegisterEditBodyShapesNode();
}

/**
 * Replace individual generated collision elements with hand-authored ones.
 *
 * Sits downstream of generation so unedited elements keep following their generator; an overridden
 * one is frozen at the authored values. The overrides are normally authored with the Edit Body Shapes
 * tool, which manipulates them in the construction viewport, but they stay editable here.
 *
 * The overrides live in the tool-node snapshot set rather than in a property of their own, so the
 * artist can keep several passes and step between them. FDataflowToolNode supplies the snapshot
 * list UI, undo, and copy/paste of the payload.
 *
 * Unlike its neighbours this does not derive from FRigidDataflowNode: that base lives in Private,
 * and the editing tool has to name this type from another module.
 */
USTRUCT()
struct FDataflowEditBodyShapes : public FDataflowToolNode
{
	GENERATED_BODY()
	// No DATAFLOW_NODE_RENDER_TYPE: declaring one would route the State output through the legacy
	// rendering facade, which draws flat opaque shapes. Leaving it off hands the output to
	// FPhysicsAssetStateSurfaceRenderableType instead, which draws them translucent over the mesh.
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowEditBodyShapes, "Edit Body Shapes", "PhysicsAsset", "")

public:

	FDataflowEditBodyShapes(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid())
		: FDataflowToolNode(InParam, InGuid)
	{
		RegisterInputConnection(&State);
		RegisterOutputConnection(&State, &State);
	}

	/**
	 * The incoming state, before any override is applied.
	 * The editing tool needs the generated values as its baseline: they are what tells an edited
	 * element from an untouched one, and what Reset puts back.
	 */
	CHAOSRIGIDASSETNODES_API FPhysicsAssetDataflowState GetGeneratedState(UE::Dataflow::FContext& Context) const;

	/** The overrides held by the active snapshot, or none when the node has never been edited. */
	CHAOSRIGIDASSETNODES_API TArray<FRigidAssetShapeOverride> GetShapeOverrides(const UE::Dataflow::FContext& Context) const;

	/** Record the overrides as a new snapshot and invalidate, so downstream picks them up. */
	CHAOSRIGIDASSETNODES_API void SaveShapeOverrides(UE::Dataflow::FContext& Context, TConstArrayView<FRigidAssetShapeOverride> Overrides);

	/**
	 * Undo record for a SaveShapeOverrides, to be taken *before* it runs.
	 * Snapshot bookkeeping lives in the base class, so restoring has to put the whole set back
	 * rather than just the override array - otherwise undo leaves the added snapshot behind.
	 */
	CHAOSRIGIDASSETNODES_API static TUniquePtr<FToolCommandChange> MakeSnapshotChange(
		FDataflowEditBodyShapes& Node, TSharedPtr<UE::Dataflow::FContext> Context);

private:

	// Bodies to edit. Elements without an override pass through as generated.
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "State"))
	FPhysicsAssetDataflowState State;

	void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
