// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "UObject/ObjectPtr.h"

class UMaterialInterface;
class UStaticMesh;
struct FEntityMetaDataMeshComponentCollision;
struct FEntityMetaDataMeshComponentValues;

namespace UE::SceneGraphAPI::Mass
{
	struct FDetachedMassEntitySharedDesc;
}

#define UE_API COMPONENT_API

#if WITH_EDITORONLY_DATA

/** What Mass presents for a mesh whose entity is not loaded, from its recorded values (FEntityMetaDataMeshComponentValues). */
namespace UE::SceneGraphMass
{
	/** Whether a mesh with these values is in the world at all (UE::SceneGraph::MeshVisualization::ShouldAddToWorld). */
	UE_API bool IsMeshInWorld(const FEntityMetaDataMeshComponentValues& Values);

	/**
	 * Adds to the shared desc of detached Mass entities (UE::SceneGraphAPI::Mass::CreateDetachedMassEntities) the mesh elements a loaded
	 * mesh component stages when it enters the world (FMeshEntityComponentImpl_Mass::AddToWorld), minus what only a loaded entity has:
	 * its typed element, custom primitive data, a render pose, a stats category.
	 * The composition is this function's own, to keep in step with AddToWorld. The two share what decides the values: the
	 * UE::SceneGraph::MeshVisualization rules and fragment builder, and the ISM batching eligibility.
	 * Collision gives the visualization fragment its CollisionEnabled (Collidable, what the collision view modes show); the collision
	 * settings of the body are the caller's to add.
	 * OverrideMaterials is slot aligned, as UE::EntityMetaData::Read::BuildMaterialInstances gives it; empty for no override.
	 * The fragments reference the mesh and the materials weakly: the caller keeps them in memory.
	 */
	UE_API void AddMeshToDetachedEntity(const FEntityMetaDataMeshComponentValues& Values, const FEntityMetaDataMeshComponentCollision& Collision,
		const UStaticMesh& StaticMesh, TConstArrayView<TObjectPtr<UMaterialInterface>> OverrideMaterials,
		UE::SceneGraphAPI::Mass::FDetachedMassEntitySharedDesc& InOutDesc);
} // UE::SceneGraphMass

#endif // WITH_EDITORONLY_DATA

#undef UE_API
