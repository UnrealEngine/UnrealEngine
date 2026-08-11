// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Collision/CollisionVolume.h"
#include "SceneGraph.mesh_part.gen.h"
#include "SceneGraph.mesh_part_collision_element.gen.h"
#include "SceneGraph.has_mesh_part_support.gen.h"

#define UE_API COMPONENT_API

class UMeshPartAssetUserData;

namespace verse
{
	class mesh_component;
	class FMeshPartPhysicsAssociation;

	class mesh_part : public UObject
	{
		MESH_PART_DEF();

	protected:
		friend class mesh_component;

		// Initialization function called by mesh_component when it is initialized
		void OnInitializedInternal(TObjectPtr<mesh_component> InOwner, const FName InName);
		void OnBeginSimulationInternal();
		void OnEndSimulationInternal();

		bool UE_API IsSupportedForNetworking() const override;

	public:

		// The mesh_component who owns this mesh part instance
		TObjectPtr<mesh_component> GetOwner();
		const TObjectPtr<mesh_component> GetOwner() const;

		// Name of this mesh part
		// NOTE: This is useful to have, but is mostly for debug info.
		//       Should we compile it out of shipping?
		FName Name;

		// Verse API
		void UE_API GetMeshPartTransform(::FVTransform&) const;
		TVal<TNonNullPtr<verse::has_collision_impl>> HasCollisionImpl{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TNonNullPtr<verse::has_dynamics_impl>> HasDynamicsImpl{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TNonNullPtr<verse::has_ue_physics_properties_impl>> HasUEPhysicsPropertiesImpl{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TNonNullPtr<verse::has_origin_impl>> HasOriginImpl{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		void UE_API ApplyShow(bool bNewShown);

		// Internal
		TUniquePtr<verse::FMeshPartPhysicsAssociation> PhysicsAssociation;

		FName OriginSocketName;

		// A mesh_part can map to several material slots
		TArray<FName> HideMaterialSlotNames;

	protected:

		UPROPERTY()
		TObjectPtr<mesh_component> Owner;

		const UMeshPartAssetUserData* GetAssetUserData() const;

		// diagnosable implementation.
		UE_API TNonNullPtr<verse::diagnostic> GetDiagnostic() const;
	};

	class mesh_part_collision_element : public collision_element
	{
		MESH_PART_COLLISION_ELEMENT_DEF();

	public:

		TVal<TArray<TNonNullPtr<verse::mesh_part>>> MeshParts;
	};
}

#undef UE_API
