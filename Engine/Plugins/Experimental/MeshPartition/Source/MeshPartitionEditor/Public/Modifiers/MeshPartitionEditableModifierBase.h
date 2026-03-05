// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DynamicMesh/DynamicMesh3.h"
#include "Math/MathFwd.h"
#include "MeshPartitionModifierComponent.h"

#include "MeshPartitionEditableModifierBase.generated.h"

namespace UE::MeshPartition
{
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

	// Apply any custom, modifier-specific initialization to the extracted mesh before launching tooling to edit it
	virtual void PrepareForEdit(FDynamicMesh3& EditMesh) const
	{
	}

	// Bounds to use for editing the modifier.
	// Note: Is allowed to differ from ComputeBounds
	virtual TArray<FBox> GetBoundsForEdit() const
	{
		return ComputeBounds();
	}


};
} // namespace UE::MeshPartition
