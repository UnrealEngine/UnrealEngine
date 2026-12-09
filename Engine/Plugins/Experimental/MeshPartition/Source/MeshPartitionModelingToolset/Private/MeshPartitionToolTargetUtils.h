// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoxTypes.h"
#include "Containers/Map.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;

namespace UE::MeshPartition
{
class APreviewSection;
class UEditableModifierBase;
class UMeshProviderModifier;
struct FEditWeightChannelInfo;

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
 * Welds the builder's output into one connected mesh for editing, keeping its split UV islands (attributes are not
 *  welded). Also closes the T-junctions where sections tessellated differently meet: left open, they are boundaries the
 *  sculpt tools' boundary lock pins while the stroke moves the rest.
 *  Replaces the normals with one smooth normal per vertex.
 *  Call on the mesh in builder space, before any transform: its single-precision positions set the weld tolerance.
 */
void WeldBuiltMeshSeams(UE::Geometry::FDynamicMesh3& InOutMesh);

/** Map of hidden preview sections to their spawned surrounding-context cut-out preview actors. */
using FPreviewCutoutActorMap = TMap<TWeakObjectPtr<APreviewSection>, TWeakObjectPtr<AActor>, FDefaultSetAllocator,
	TWeakObjectPtrMapKeyFuncs<TWeakObjectPtr<APreviewSection>, TWeakObjectPtr<AActor>>>;

/** Destroys every spawned cut-out preview actor and empties the map. */
void DestroyPreviewActors(FPreviewCutoutActorMap& InOutPreviewActors);

/**
 * Unhides each hidden base section's current preview section, unbinds InListener from its
 *  reassignment delegate, and resets the array.
 */
void RestoreHiddenBaseSections(TArray<TWeakObjectPtr<UMeshProviderModifier>>& InOutHiddenBaseSections, const UObject& InListener);

/** Removes InOutHandle from the Show Editing Region Only settings delegate, tolerating engine shutdown. */
void UnbindShowEditingRegionOnlyChanged(FDelegateHandle& InOutHandle);

UE::Geometry::FDynamicMeshWeightAttribute* FindWeightLayerByName(UE::Geometry::FDynamicMeshAttributeSet& InAttributes, FName InChannelName);
const UE::Geometry::FDynamicMeshWeightAttribute* FindWeightLayerByName(const UE::Geometry::FDynamicMeshAttributeSet& InAttributes, FName InChannelName);

/** @return Whether tools should edit the channel's built values. False for internal and disabled channels, and near-zero blend weights. */
bool IsChannelComposable(const FEditWeightChannelInfo& InChannelInfo);

/**
 * @param InProjectionScale Projection scale at the vertex, from UEditableModifierBase::PrepareForEdit.
 * @return The channel value the builder produces at a vertex, before bClampRange.
 */
float ComposeChannelValue(const FEditWeightChannelInfo& InChannelInfo, float InPreviousValue, float InStoredValue, float InProjectionScale);

} // namespace UE::MeshPartition
