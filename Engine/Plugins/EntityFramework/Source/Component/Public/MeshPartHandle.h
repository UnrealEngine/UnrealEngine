// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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

	namespace MeshPartHandleDataPrivate
	{
		template <typename T>
		const T* GetObject(const TOptional<TNonNullPtr<T>>& Optional)
		{
			return Optional.IsSet() ? Optional.GetValue().Get() : nullptr;
		}
	}

	// Identity of the entity/mesh_component/mesh_part one end of a hit names. Hit tracking keys on this,
	// since native code can't read a built mesh_part_handle back.
	inline bool MeshPartHandleDataIdentityEquals(const mesh_part_handle_data& A, const mesh_part_handle_data& B)
	{
		using namespace MeshPartHandleDataPrivate;
		return GetObject(A.Entity) == GetObject(B.Entity)
			&& GetObject(A.MeshComponent) == GetObject(B.MeshComponent)
			&& GetObject(A.MeshPart) == GetObject(B.MeshPart);
	}

	inline uint32 GetMeshPartHandleDataIdentityHash(const mesh_part_handle_data& Key)
	{
		using namespace MeshPartHandleDataPrivate;
		return HashCombine(HashCombine(PointerHash(GetObject(Key.Entity)), PointerHash(GetObject(Key.MeshComponent))), PointerHash(GetObject(Key.MeshPart)));
	}

	template <typename ValueType>
	struct TMeshPartHandleDataIdentityKeyFuncs : TDefaultMapKeyFuncs<verse::mesh_part_handle_data, ValueType, false>
	{
		using KeyInitType = typename TDefaultMapKeyFuncs<verse::mesh_part_handle_data, ValueType, false>::KeyInitType;

		static bool Matches(KeyInitType A, KeyInitType B)
		{
			return MeshPartHandleDataIdentityEquals(A, B);
		}

		static uint32 GetKeyHash(KeyInitType Key)
		{
			return GetMeshPartHandleDataIdentityHash(Key);
		}
	};
}
