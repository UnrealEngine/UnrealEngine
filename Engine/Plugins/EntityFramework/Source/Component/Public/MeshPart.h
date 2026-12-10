// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Collision/CollisionVolume.h"
#include "SceneGraph.mesh_part.gen.h"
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
		void OnInitializedInternal(const FName InName);
		void OnBeginSimulationInternal();
		void OnEndSimulationInternal();

		bool UE_API IsSupportedForNetworking() const override;

	public:

		// Name of this mesh part
		// NOTE: This is useful to have, but is mostly for debug info.
		//       Should we compile it out of shipping?
		FName Name;

		// Verse API
		void UE_API GetMeshPartTransform(::FVTransform&) const;

		// The owning mesh_component, set in Verse by its field initializer (InitializerSelf).
		TVal<TNonNullPtr<verse::mesh_component>> Owner{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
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

		const UMeshPartAssetUserData* GetAssetUserData() const;

		// diagnosable implementation.
		UE_API TNonNullPtr<verse::diagnostic> GetDiagnostic() const;
	};
}

#undef UE_API
