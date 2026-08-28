// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BoxTypes.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "OrientedBoxTypes.h"

namespace UE::MeshPartition
{
class UEditableModifierBase;
class UMeshProviderModifier;

/** The two mutually exclusive kinds of selection a multi-object tool target factory can claim. */
enum class EMultiTargetSelectionKind : uint8
{
	BaseSections,
	EditableModifiers,
};

/** InObject as a base section a multi-object tool target can merge, or null. */
UMeshProviderModifier* AsUsableBase(UObject* InObject);

/** InObject as an editable modifier the compose path can edit, or null. */
UEditableModifierBase* AsUsableEditableModifier(UObject* InObject);

/** Whether a lone usable object may build a multi-object tool target, or whether a more specific one is preferred. */
bool AllowMultiTargetForSingleObject();

/**
 * Shared arbitration for the multi-section and multi-modifier tool target factories.
 * @return The number of targets to build: 0 or 1.
 */
int32 CanBuildMultiTargetForSelection(const TArray<UObject*>& InObjects, EMultiTargetSelectionKind InKind, TArray<bool>& OutWouldBeUsed);

/**
 * Helper method used to split triangles out to sections, via bounding boxes
 *
 * @param DefaultAssignment If no bounds are valid, all triangles will be assigned this value.
 * @return Array mapping triangle IDs to the index of the triangle centroid's closest Bounds
 */
TArray<int32> AssignMeshTrisToClosestBounds(
	const UE::Geometry::FDynamicMesh3& Mesh,
	const TArray<UE::Geometry::FAxisAlignedBox3d>& Bounds,
	int32 DefaultAssignment = 0);

/**
 * Grows the bounds used to cut the tool preview's hole, so a thin gap delimits the editable region.
 * 
 * @param InBounds The bounds to grow.
 * @return Expanded bounds.
 */
TArray<UE::Geometry::FOrientedBox3d> ExpandBoundsForPreviewCutout(TConstArrayView<UE::Geometry::FOrientedBox3d> InBounds);

} // namespace UE::MeshPartition
