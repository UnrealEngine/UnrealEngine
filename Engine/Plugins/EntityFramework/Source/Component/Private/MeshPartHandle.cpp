// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartHandle.h"
#include "Entity.h"
#include "MeshEntityComponent.h"
#include "MeshPart.h"

// Generated declarations with the module API macro; avoids C2375 in unity builds.
#include "Component.gen.h"

#include "SceneGraph.mesh_part_handle_data.gen.ipp"
#include "SceneGraph.mesh_part_cache.gen.ipp"

namespace verse
{
	// A <native> class needs its interop in exactly one TU.
	MESH_PART_CACHE_IMPL();

	mesh_part_handle_data::mesh_part_handle_data()
	{
	}
}

namespace verse::SceneGraph
{
	TOptional<TNonNullPtr<verse::mesh_part>> GetMeshPart_Internal(TNonNullPtr<verse::mesh_part> MeshPart)
	{
		// TODO: Determine accessibility
		return MeshPart;
	}
}
