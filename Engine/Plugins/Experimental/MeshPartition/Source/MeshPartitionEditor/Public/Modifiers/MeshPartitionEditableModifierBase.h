// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DynamicMesh/DynamicMesh3.h"
#include "Math/MathFwd.h"
#include "MeshPartitionModifierComponent.h"

#include "MeshPartitionEditableModifierBase.generated.h"

namespace UE::MeshPartition
{
// How the builder folds one of a modifier's weight channels into the value the modifiers before it produced.
enum class EEditWeightChannelMethod : uint8
{
	// Materialised on the edit mesh and stored, but never applied to the built mesh.
	Disabled,
	// Replaces the value already there, lerped by BlendWeight.
	Set,
	// Adds onto the value already there, scaled by BlendWeight.
	Add,
};

struct FEditWeightChannelInfo
{
	FName ChannelName;
	EEditWeightChannelMethod Method = EEditWeightChannelMethod::Set;
	float BlendWeight = 1.f;
	bool bClampRange = false;
	bool bInternalChannel = false;
	// False if the modifier has no stored values for the channel. PrepareForEdit then writes values that don't change the built result.
	bool bHasStoredValues = true;
};

/**
* A base class for modifiers that want to support direct editing via a tool target
*/
UCLASS(MinimalAPI, Abstract)
class UEditableModifierBase : public MeshPartition::UModifierComponent
{
	GENERATED_BODY()

public:

	UEditableModifierBase() {}

	// Whether to allow tools to launch and edit this modifier
	virtual bool SupportsToolEditing() const
	{
		// Nothing to edit if modifier is not attached to a mesh
		return GetMeshPartitionEditorComponent() != nullptr;
	}

	// Update the modifier using the updated mesh
	virtual void ApplyEditWithMesh(const FDynamicMesh3& UpdatedMesh)
	{
	}

	// Register channel entries for the attribute channels InMesh carries data in.
	// Callers must have a transaction open: this Modify()s the modifier, and a Modify() with none open is a silent no-op.
	virtual void RegisterChannelsPresentInMesh(const FDynamicMesh3& InMesh, TConstArrayView<FName> InChannelsToIgnore = {})
	{
	}

	// Apply any custom, modifier-specific initialization to the extracted mesh before launching tooling to edit it
	virtual void PrepareForEdit(FDynamicMesh3& EditMesh) const
	{
	}

	// PrepareForEdit, additionally reporting how much of what it wrote at each vertex the builder will apply: 1 = all,
	//  0 = none (the projection missed, or a boundary falloff faded it out). Multiplies a weight channel's BlendWeight.
	virtual void PrepareForEdit(FDynamicMesh3& InOutEditMesh, TArray<float>& OutVertexProjectionScales) const
	{
		OutVertexProjectionScales.Reset();
		PrepareForEdit(InOutEditMesh);
	}

	// Whether PrepareForEdit hands the base sculpt layer back as it received it. A modifier that rewrites base
	//  positions cannot be composed with others: a composed stack keeps one shared base and only stacks offsets.
	virtual bool PreservesBaseLayerForEdit() const
	{
		return true;
	}

	// The attribute weight channels PrepareForEdit materialises on the edit mesh, and how the builder applies each.
	virtual void GetEditWeightChannels(TArray<FEditWeightChannelInfo>& OutChannels) const
	{
	}

	// Bounds to use for editing the modifier.
	// As opposed to ComputeBounds, these bounds are oriented to allow edited modifiers to more tightly fit their shape.
	// This is especially important for the tools to generate a nice preview.
	// Note: Is allowed to differ from ComputeBounds
	virtual TArray<Geometry::FOrientedBox3d> GetBoundsForEdit() const
	{
		TArray<FBox> ModifierBounds = ComputeBounds();
		TArray<Geometry::FOrientedBox3d> OrientedBounds;
		Algo::Transform(ModifierBounds, OrientedBounds, [](const FBox& Box)
			{
				Geometry::FOrientedBox3d OrientedBox(Box); // Boxes returned by ComputeBounds are in world space already and orienting them would cause them to be larger than they should be.
				return OrientedBox;
			});
		return OrientedBounds;
	}


};
} // namespace UE::MeshPartition
