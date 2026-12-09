// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationElement.h"
#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UWorld;
struct FBodyInstance;
struct FPackedMeshBatch;

namespace verse
{
	class mesh_component;
}

namespace UE::SceneGraph::PackedMesh::Private
{
	struct FBatchNavigationSnapshot;
}

/**
 * Navigation of one packed mesh batch: one navigation element covering the batch's instances, exported the way an ISM
 * component built from the batch descriptor exports them. Owned and driven by the batch's physics state, so a batch
 * affects navigation only while it has bodies. Game thread only.
 *
 * The element's export delegates can run on a navigation worker thread, and after the element was removed, so they only
 * read an immutable snapshot they share ownership of, never this object or the packed mesh.
 */
struct FPackedMeshBatchNavigation
{
	FPackedMeshBatchNavigation() = default;
	~FPackedMeshBatchNavigation();

	FPackedMeshBatchNavigation(const FPackedMeshBatchNavigation&) = delete;
	FPackedMeshBatchNavigation(FPackedMeshBatchNavigation&&) = delete;
	FPackedMeshBatchNavigation& operator=(const FPackedMeshBatchNavigation&) = delete;
	FPackedMeshBatchNavigation& operator=(FPackedMeshBatchNavigation&&) = delete;

	/** Copies the batch's live instances and their navigation box, then refreshes. Called once the batch's bodies were created. */
	void Rebuild(const FPackedMeshBatch& Batch, int32 BatchIndex, const FTransform& ComponentTransform, const verse::mesh_component& MeshComponent, const FBodyInstance& BodyPrototype);

	/** Registers, updates or unregisters the element from the instances Rebuild copied, ComponentTransform and the current navigation relevance. */
	void Refresh(const FPackedMeshBatch& Batch, int32 BatchIndex, const FTransform& ComponentTransform, const verse::mesh_component& MeshComponent, const FBodyInstance& BodyPrototype);

	/** Unregisters the element, if any, and drops the instance copy. */
	void Reset();

	bool IsRegistered() const
	{
		return Handle.IsValid();
	}

	/** Heap memory of the instance copy the export reads, which the snapshots built from it share; 0 while none is kept. */
	SIZE_T GetAllocatedSize() const
	{
		return Instances.IsValid() ? sizeof(TArray<FTransform>) + Instances->GetAllocatedSize() : 0;
	}

#if WITH_AUTOMATION_WORKER
	/** A copy of the registered element, built from the same snapshot, or nullptr while unregistered. See UE::SceneGraph::PackedMesh::MakeBatchNavigationElementForTest. */
	TSharedPtr<FNavigationElement> MakeElementForTest(const verse::mesh_component& MeshComponent, int32 BatchIndex) const;

	/** Number of instance transforms kept for the export, 0 when none. See UE::SceneGraph::PackedMesh::GetNumBatchNavigationInstancesForTest. */
	int32 GetNumInstancesForTest() const
	{
		return Instances.IsValid() ? Instances->Num() : 0;
	}
#endif // WITH_AUTOMATION_WORKER

private:
	void Unregister();
	void ConfigureElement(const verse::mesh_component& MeshComponent, FNavigationElement& OutElement) const;

	/** Handle of the registered element; invalid while unregistered. */
	FNavigationElementHandle Handle;

	/** World the element is registered in, so it is removed from there even once the component left it. */
	TWeakObjectPtr<UWorld> RegisteredWorld;

	/** Component-space transforms of the batch's live instances as of the last Rebuild, shared by every snapshot built since. */
	TSharedPtr<const TArray<FTransform>, ESPMode::ThreadSafe> Instances;

	/** Navigation bounds of one instance in its own space, read from the part mesh at the last Rebuild. */
	FBox InstanceNavigationBox = FBox(ForceInit);

	/** Component-space union of the live instances' navigation bounds, as of the last Rebuild. */
	FBox LocalNavigationBox = FBox(ForceInit);

	/** What the registered element's delegates read; null while unregistered. */
	TSharedPtr<const UE::SceneGraph::PackedMesh::Private::FBatchNavigationSnapshot, ESPMode::ThreadSafe> Snapshot;
};
