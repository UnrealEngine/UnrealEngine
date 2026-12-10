// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/NotNull.h"

#define UE_API MASSENGINE_API

class UObject;
class UStaticMesh;
enum class EProcessorExecutionFlags : uint8;
struct FMassEntityHandle;
struct FMassEntityManager;
struct FMassNavigationRelevantParameters;
struct FMassPhysicsCollisionSettingsFragment;
struct FMassRenderISMFragment;
struct FMassStaticMeshFragment;
struct FNavigationElement;
struct FTransformFragment;

namespace UE::Mass::Navigation
{
	/**
	 * Clears EProcessorExecutionFlags::Client from InFlags when the world Owner belongs to disallows client-side navigation,
	 * for processors whose work only matters where a navigation system exists.
	 * Meant to be called from UMassProcessor::GetExecutionFlagsInternal, which is the point where a world is known.
	 * @see FNavigationSystem::ShouldAllowClientSideNavigation
	 */
	UE_API EProcessorExecutionFlags PruneClientExecutionFlagIfNeeded(TNotNull<const UObject*> Owner, EProcessorExecutionFlags InFlags);

	/**
	 * True when the fragments describe geometry the navigation system should know about.
	 * That is collision that may affect navigation, queries and blocks pawns or vehicles, and a compiled mesh with navigation data.
	 * The scale must not be nearly zero and an ISM group needs a live instance.
	 * @param GroupInstances the instance slots of an ISM group entity, null for a single mesh entity
	 */
	UE_API bool IsNavigationRelevant(const FMassPhysicsCollisionSettingsFragment& CollisionSettingsFragment, const FMassStaticMeshFragment& MeshFragment
		, const FTransformFragment& TransformFragment, const FMassRenderISMFragment* GroupInstances);

	/**
	 * Fills OutElement's bounds, transform, body setup and export delegates from an entity's fragments.
	 * A single mesh exports at the entity transform.
	 * An ISM group exports the mesh once at the identity with a per-instance transform delegate that places it at every live instance.
	 * Its live instances are snapshotted here, so an instance edit is not exported until the element is registered again.
	 * MeshChanged, CollisionSettingsChanged, a move past the dirty throttle, or a loss and regain of navigation relevance registers it again.
	 * So does the end of an asynchronous mesh build in the editor.
	 * Where the dirty throttle applies, a TransformChanged that leaves the group transform within the jitter floors does not.
	 * Where it does not, an editor world included, every TransformChanged registers it again (UMassDirtyNavigationRelevantUpdateProcessor).
	 * A group move under the throttle thresholds updates the navmesh once the group settles, at its settled transform.
	 * A sustained fast translation of the group pivot takes the element out of the navmesh until the group settles.
	 * A spin or scale in place, or a single jump after rest, does not.
	 * Game thread only, with a mesh that is not compiling, as IsNavigationRelevant checks.
	 * @param GroupInstances the instance slots of an ISM group entity, null for a single mesh entity
	 */
	UE_API void ConfigureNavigationElement(FMassEntityManager& EntityManager, const FMassStaticMeshFragment& MeshFragment
		, const FTransformFragment& TransformFragment, const FMassNavigationRelevantParameters& Parameters, const FMassRenderISMFragment* GroupInstances
		, FNavigationElement& OutElement);

	/**
	 * ConfigureNavigationElement reading the fragments off the entity, group slots included when it has them.
	 * Returns false, leaving OutElement untouched, when the entity is invalid or not built, or lacks the mesh, transform or parameters.
	 */
	UE_API bool ConfigureNavigationElement(FMassEntityManager& EntityManager, FMassEntityHandle Entity, FNavigationElement& OutElement);

	/**
	 * Gives an entity the mesh, collision and parameter shared fragments the navigation processors key on.
	 * Meant for entities built outside the SceneGraph publishers, such as an ISM group.
	 * The mesh and collision fragments the entity already carries keep their values.
	 * Parameters replace the ones the entity carries, defaults included, which registers its element again when they differ.
	 * The processors only supply default parameters to an entity without any.
	 * Deferred to the next command flush while Mass requires deferred commands or the entity's build is pending.
	 * Game thread only.
	 */
	UE_API void AddNavigationRelevance(FMassEntityManager& EntityManager, FMassEntityHandle Entity, TNotNull<const UStaticMesh*> StaticMesh
		, const FMassPhysicsCollisionSettingsFragment& CollisionSettings, const FMassNavigationRelevantParameters& Parameters);
}

#undef UE_API
