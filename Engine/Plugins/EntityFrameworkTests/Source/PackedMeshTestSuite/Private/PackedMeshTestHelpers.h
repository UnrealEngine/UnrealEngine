// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "Math/Vector2D.h"
#include "Misc/OutputDevice.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

class IPrimitiveComponent;
class IStaticMeshComponent;
class FPrimitiveSceneProxy;
class UMaterialInterface;
class UPackage;
class UPackedMesh;
class UObject;
class UStaticMesh;
class UWorld;
class FAutomationTestBase;
struct FHitResult;

namespace verse
{
	class entity;
	class material;
	class mesh_component;
}

namespace UE::PackedMeshTests
{
	struct FPackedMeshEntity
	{
		verse::entity* Entity = nullptr;
		verse::mesh_component* MeshComponent = nullptr;
		UPackedMesh* PackedMesh = nullptr;
	};

	UStaticMesh* LoadCube();
	UStaticMesh* LoadSphere();

	/**
	 * One batch of Mesh instances at Transforms, all slots overridden with MaterialOverrides when given. Outered to Outer.
	 * MakePackedMeshEntity below supports two choices of Outer for a packed mesh that will be used by an entity the test
	 * initializes: something that does not move, such as the world, whose stable path the wrapper records by
	 * SetAssetPath (entity::Initialize re-outers a detached entity, which would invalidate a path recorded against
	 * the entity itself); or an entity, which MakePackedMeshEntity reuses as the returned entity and binds the
	 * packed mesh to by reference through SetInlinedPackedMesh instead, so re-outering never invalidates it.
	 */
	UPackedMesh* BuildPackedMesh(UObject* Outer, UStaticMesh* Mesh, TConstArrayView<FTransform> Transforms, TConstArrayView<TObjectPtr<UMaterialInterface>> MaterialOverrides = TConstArrayView<TObjectPtr<UMaterialInterface>>());

	/**
	 * Detached entity (transform + mesh component) whose packed_mesh wrapper points at PackedMesh: by reference when
	 * PackedMesh is inlined in an entity, which becomes the returned entity, and by path otherwise.
	 * When PackedMesh is null it reports an error on the running test and returns an empty FPackedMeshEntity, so a caller stops right after with ENTITY_TEST_NOT_NULL on the returned MeshComponent.
	 */
	FPackedMeshEntity MakePackedMeshEntity(UWorld& World, UPackedMesh* PackedMesh);

	void AddToScene(const FPackedMeshEntity& PackedMeshEntity, UWorld& World);
	void Shutdown(FPackedMeshEntity& PackedMeshEntity, UWorld& World);

	int32 CountPrimitives(verse::mesh_component& MeshComponent);

	/** The scene proxy of batch BatchIndex, or null while it has none, which is always the case where the scene is null. */
	const FPrimitiveSceneProxy* GetBatchSceneProxy(verse::mesh_component& MeshComponent, int32 BatchIndex);

	/** Visits every IPrimitiveComponent the engine resolves for MeshComponent, in batch order for a packed mesh. */
	void ForEachPrimitive(verse::mesh_component& MeshComponent, TFunctionRef<void(IPrimitiveComponent&)> Func);

	/** Visits every IStaticMeshComponent the engine resolves for MeshComponent, in batch order for a packed mesh. */
	void ForEachStaticMeshInterface(verse::mesh_component& MeshComponent, TFunctionRef<void(IStaticMeshComponent&)> Func);

	void TickWorld(UWorld& World, int32 NumFrames);

	/** Sweeps a 10 cm sphere straight down through XY onto the world. */
	bool SweepDownAt(UWorld& World, const FVector2D& XY, FHitResult& OutHit);

	/** Puts a mesh through the rebuild every property edit triggers, and waits for it. */
	void FinishBuild(UStaticMesh* Mesh);

	/**
	 * Clears the flags that keep Package and everything in it alive and marks them garbage, so a GC pass can actually reclaim
	 * them. Takes a weak pointer because RF_Standalone only keeps an object alive in the editor: outside it, any GC pass that
	 * ran since the package was created, such as the one tearing down a test world, may already have reclaimed it.
	 */
	void DestroyScratchPackage(const TWeakObjectPtr<UPackage>& Package);

	/**
	 * Three-section mesh duplicated from the engine shader ball and re-slotted with named materials (Bark, Leaves,
	 * Moss), so slot order and per-slot resolution are observable and a later property edit goes through the same
	 * rebuild an authored mesh does. Outered to World.
	 */
	UStaticMesh* MakeSlottedMesh(UWorld& World, const TCHAR* Name, UMaterialInterface* BarkMaterial, UMaterialInterface* LeavesMaterial, UMaterialInterface* MossMaterial);

	/** One instance of Mesh at the origin whose slot SlotIndex is explicitly overridden with Material. Outered to World. */
	UPackedMesh* BuildPackedMeshWithOverride(UWorld& World, UStaticMesh* Mesh, int32 SlotIndex, UMaterialInterface* Material);

	/** Reassigns the default material of one slot and rebuilds. */
	void ReassignSlotMaterial(UStaticMesh* Mesh, int32 SlotIndex, UMaterialInterface* Material);

	/** Verse material wrapper pointing at Material, outered to Owner. */
	verse::material* MakeVerseMaterial(verse::mesh_component& Owner, UMaterialInterface* Material);

	/**
	 * Material the batch at BatchIndex currently renders in slot SlotIndex, read from the batch render state's own
	 * cached resolution rather than recomputed from the packed mesh, so the assertion matches what the proxy draws.
	 */
	UMaterialInterface* GetRenderedSlotMaterial(verse::mesh_component& MeshComponent, int32 BatchIndex, int32 SlotIndex);

	/**
	 * Whether a batch proxy draws Material in any of its sections, read off the proxy. Its address cannot tell whether it was rebuilt:
	 * the one it replaced is deleted before it is created, so it can reuse that address. A batch draws a Nanite part with a
	 * Nanite::FSceneProxy and any other with an FInstancedStaticMeshSceneProxy.
	 */
	bool DrawsMaterial(const FPrimitiveSceneProxy& Proxy, const UMaterialInterface* Material);

	/** Whether a batch proxy draws Material in a section that renders material slot MaterialIndex of its part mesh, which tells apart edits that reorder slots without changing the set of materials drawn. */
	bool DrawsMaterialInSlot(const FPrimitiveSceneProxy& Proxy, int32 MaterialIndex, const UMaterialInterface* Material);

	/**
	 * Whether a batch proxy draws PartMesh, read off the proxy. Its address cannot tell: the one it replaced is deleted before it is
	 * created, so it can reuse that address. A batch draws a Nanite part with a Nanite::FSceneProxy and any other with an
	 * FInstancedStaticMeshSceneProxy. A non-Nanite proxy holds the render data of the mesh it was built from, so it stops matching once
	 * a build replaces that render data; a Nanite proxy only names its mesh, so it cannot tell a rebuilt proxy from a stale one.
	 */
	bool DrawsPartMesh(const FPrimitiveSceneProxy& Proxy, const UStaticMesh* PartMesh);

	/** Whether a primitive added to the world gets a scene proxy. A process without a renderer (-nullrhi) gets a null scene, which drops every primitive and queues no removal. */
	bool HasSceneProxies();

	/** Reports the skip on Test and returns false when the process has no scene proxies to inspect. */
	bool CanInspectSceneProxies(FAutomationTestBase& Test);

	/**
	 * Navigation elements the world's navigation repository holds whose owner has the path name OwnerPathName, or every
	 * element of the world when OwnerPathName is empty. Read from the repository's dump command, its only query surface.
	 * A packed mesh registers one element per navigation-relevant batch. Reports on Test and returns INDEX_NONE when the
	 * world has no repository or the command is missing.
	 */
	int32 CountNavigationElements(FAutomationTestBase& Test, UWorld& World, const FString& OwnerPathName);

	/**
	 * Bounds of the element the world's navigation repository holds for the owner with path name OwnerPathName and the
	 * sub-element id SubElementId, read from the repository's dump command. This is the copy the navigation octree is
	 * rebuilt from. Reports on Test and returns an invalid box when the repository holds no such element.
	 */
	FBox FindNavigationElementBounds(FAutomationTestBase& Test, UWorld& World, const FString& OwnerPathName, int32 SubElementId);

	/** Counts log lines containing a fragment while it is in scope, so a test can assert that nothing was logged. */
	class FScopedLogFragmentCounter : public FOutputDevice
	{
	public:
		explicit FScopedLogFragmentCounter(const FString& InFragment);
		virtual ~FScopedLogFragmentCounter() override;

		UE_NONCOPYABLE(FScopedLogFragmentCounter);

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override;

		// The redirector only delivers to a device synchronously, from whichever thread is logging, when the device
		// reports it can be used from multiple threads at once; otherwise it is queued for the dedicated logging
		// thread and may still be pending when the scope ends and GetCount() is read.
		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

		int32 GetCount() const
		{
			return Count.load();
		}

	private:
		FString Fragment;
		std::atomic<int32> Count = 0;
	};
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
