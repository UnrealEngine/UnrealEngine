// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Component.h"

#include "SceneGraph.mesh_part_handle_data.gen.h"
#include "SceneGraph.mesh_part_cache.gen.h"

namespace verse
{
	struct mesh_part_handle_data
	{
		MESH_PART_HANDLE_DATA_BODY();

	public:
		COMPONENT_API mesh_part_handle_data();

		// Verse API
		TOptional<TNonNullPtr<verse::entity>> Entity;
		TOptional<TNonNullPtr<verse::mesh_component>> MeshComponent;
		TOptional<TNonNullPtr<verse::mesh_part>> MeshPart;
	};

	// Holds the shared dummy handle used when SceneGraph.GenerateMeshHits is off; Verse fills it.
	class mesh_part_cache : public UObject
	{
		MESH_PART_CACHE_DEF();
	};

	// Keys hit tracking on the entity/mesh_component/mesh_part of one end of a hit, since native code
	// can't read a built mesh_part_handle back.
	template <typename ValueType>
	struct TMeshPartHandleDataIdentityKeyFuncs : TDefaultMapKeyFuncs<verse::mesh_part_handle_data, ValueType, false>
	{
		using KeyInitType = typename TDefaultMapKeyFuncs<verse::mesh_part_handle_data, ValueType, false>::KeyInitType;

		static bool Matches(KeyInitType A, KeyInitType B)
		{
			return GetEntity(A) == GetEntity(B) && GetMeshComponent(A) == GetMeshComponent(B) && GetMeshPart(A) == GetMeshPart(B);
		}

		static uint32 GetKeyHash(KeyInitType Key)
		{
			return HashCombine(HashCombine(PointerHash(GetEntity(Key)), PointerHash(GetMeshComponent(Key))), PointerHash(GetMeshPart(Key)));
		}

	private:
		static const verse::entity* GetEntity(KeyInitType Key)
		{
			return Key.Entity.IsSet() ? Key.Entity.GetValue().Get() : nullptr;
		}

		static const verse::mesh_component* GetMeshComponent(KeyInitType Key)
		{
			return Key.MeshComponent.IsSet() ? Key.MeshComponent.GetValue().Get() : nullptr;
		}

		static const verse::mesh_part* GetMeshPart(KeyInitType Key)
		{
			return Key.MeshPart.IsSet() ? Key.MeshPart.GetValue().Get() : nullptr;
		}
	};
}
