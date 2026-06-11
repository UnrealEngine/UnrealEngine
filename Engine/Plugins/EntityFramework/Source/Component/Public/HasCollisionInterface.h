// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigidPhysicsCore/Collision/CollisionVolume.h"
#include "RigidPhysicsCore/Collision/CollisionMaterial.h"
#include "RigidPhysicsCore/Collision/CollisionQuery.h"
#include "UpdateConnector.h"
#include "SceneGraph.has_collision.gen.h"
#include "SceneGraph.has_collision_impl.gen.h"

#define UE_API COMPONENT_API

namespace Chaos
{
	struct FCollisionEventData;
	struct FMaterialHandle;
}

namespace verse
{
	class component;
	class mesh_component;
	class mesh_part;
	class mesh_part_collision_element;
	class listenable;
	class FVerseRigidBody;
	class FVersePhysicsScene;
	class has_ue_physics_properties_impl;

	class has_collision_impl : public UObject
	{
		HAS_COLLISION_IMPL_DEF();

	public:

		// Verse API
		UE_API bool GetCollidableImpl() const;
		UE_API void SetCollidableImpl(bool In);
		UE_API void OnRep_IsCollidableInternal();

		UE_API void GetCollisionMaterialImpl(collision_material& Out) const;
		UE_API void SetCollisionMaterialImpl(collision_material const& In);
		UE_API void OnRep_CollisionMaterialInternal();

		TVal<TInterfaceInstance<listenable>> CollisionEnteredEventImpl{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TInterfaceInstance<listenable>> CollisionEventImpl{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TInterfaceInstance<listenable>> CollisionExitedEventImpl{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TInterfaceInstance<listenable>> OverlapEnteredEventImpl{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TInterfaceInstance<listenable>> OverlapExitedEventImpl{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TPtr<bool> IsCollidableInternal;
		TPtr<collision_material> CollisionMaterialInternal;

	protected:

		// called when the owning mesh component is initialized
		friend class mesh_part;
		UE_API void OnInitializedInternal(TNonNullPtr<mesh_part> InOwner);
		UE_API void OnBeginSimulationInternal();
		UE_API void OnEndSimulationInternal();

		// Boilerplate to have in order to make replication work
		UE_API bool IsSupportedForNetworking() const override;

	private:

		// "delegate handle" for a per-frame tick which we'll use to signal overlaps
		FUpdateConnector OverlapUpdateConnector;

		// Called per frame when collision is enabled to update overlap callbacks
		UE_API void FindOverlaps(float);

		// Matches overlap_hits by logical identity (source/target components and the mesh_part set wrapped by
		// each volume), so two hits representing the same pair across frames compare equal even though
		// FindOverlaps allocates fresh collision_elements each frame.
		struct FOverlapHitIdentityKeyFuncs : BaseKeyFuncs<verse::overlap_hit, verse::overlap_hit, false>
		{
			static FORCEINLINE const verse::overlap_hit& GetSetKey(const verse::overlap_hit& Element) { return Element; }
			static uint32 GetKeyHash(const verse::overlap_hit& Hit);
			static bool   Matches(const verse::overlap_hit& A, const verse::overlap_hit& B);
		};

		// List of overlaps with this object from the previous frame
		TSet<verse::overlap_hit, FOverlapHitIdentityKeyFuncs> OldOverlaps;

		struct FCollision
		{
			// Arrays of hits on particular mesh_parts
			TMap<TNonNullPtr<mesh_part>, TArray<collision_hit>> MeshPartHits;

			// Array of hits on mesh that occurred on bodies or shapes that are not mapped to a mesh part
			TArray<collision_hit> MeshComponentHits;
		};

		// Collision event handling
		void OnCollisionCallback(FVerseRigidBody* RigidBody, const Chaos::FCollisionEventData& CollisionEventData);
		void UpdateCurrCollisions(const Chaos::FCollisionEventData& CollisionEventData);

		TMap<TObjectPtr<component>, FCollision> CurrCollisions;
		TMap<TObjectPtr<component>, FCollision> PrevCollisions;

		UPROPERTY()
		TObjectPtr<mesh_part> Owner;

		bool bPendingIsCollidableRep = false;
		bool bPendingCollisionMaterialRep = false;

		bool bPendingCollisionMaterialPhysicsActor = false;

		static TObjectPtr<mesh_part_collision_element> MakeMeshPartCollisionElement(const TSet<TNonNullPtr<mesh_part>> MeshParts);


		// Temporary material registered with the chaos material manager.
		// TODO: Find a scheme for sharing materials between identical instances
		TUniquePtr<Chaos::FMaterialHandle> ChaosMaterialHandle;

		static void ApplyChaosMaterialHandleToShapes(TObjectPtr<mesh_part> Owner, TUniquePtr<Chaos::FMaterialHandle>& ChaosMaterialHandle, const IVerseCollisionMaterial& CollisionMaterial);
		static void InitCollisionMaterialFromChaosMaterial(TObjectPtr<mesh_part> Owner, IVerseCollisionMaterial& Out);

		friend has_ue_physics_properties_impl;
	};
} // namespace verse

#undef UE_API
