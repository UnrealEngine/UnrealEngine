// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "AI/Navigation/NavigationElement.h"
#include "Templates/SubclassOf.h"

#include "MassEngineNavigationFragments.generated.h"

#define UE_API MASSENGINE_API

class UNavAreaBase;
class UNavCollisionBase;
class UWorld;


/**
 * Shared Fragment holding the properties defining how a given entity should affect navigation data.
 * An entity that carries this fragment before UMassNavigationElementProcessor evaluates it keeps it.
 * The processor only supplies the defaults to entities that have none.
 * Swapping or removing it returns the entity to evaluation, which registers its element again with the new parameters or the defaults.
 */
USTRUCT()
struct FMassNavigationRelevantParameters : public FMassConstSharedFragment
{
	GENERATED_BODY()

	/** If set, navmesh will not be generated under the surface of the geometry */
	UPROPERTY()
	bool bFillCollisionUnderneathForNavData = false;

	/** If set, the geometry is rasterized as a filled convex volume rather than as a surface. */
	UPROPERTY()
	bool bRasterizeAsFilledConvexVolume = false;

	/** When set, bForceNavigationObstacle decides the export instead of the mesh's navigation collision. */
	UPROPERTY()
	bool bOverrideNavigationExport = false;

	/** Only read when bOverrideNavigationExport is set: exports the mesh as an obstacle rather than as walkable geometry. */
	UPROPERTY()
	bool bForceNavigationObstacle = false;

	/**
	 * With a non-null NavAreaClass, that area replaces the areas the mesh's navigation collision emits, or is added alone when it emits none.
	 * Ignored for an obstacle.
	 */
	UPROPERTY()
	bool bOverrideNavAreaClass = false;

	/** Only read when bOverrideNavAreaClass is set. */
	UPROPERTY()
	TSubclassOf<UNavAreaBase> NavAreaClass;

	/** bForceNavigationObstacle when bOverrideNavigationExport is set, otherwise whether NavCollision is a dynamic obstacle. */
	UE_API bool ShouldExportAsObstacle(const UNavCollisionBase& NavCollision) const;

	/** NavAreaClass when bOverrideNavAreaClass is set, null otherwise. */
	UE_API TSubclassOf<UNavAreaBase> GetOverrideNavAreaClass() const;
};

/**
 * Tag indicating that the entity has been evaluated for navigation relevance.
 * Added to all entities after initial evaluation regardless of relevance outcome,
 * so that non-relevant entities are not re-evaluated every frame.
 */
USTRUCT()
struct FMassNavigationEvaluatedTag : public FMassTag
{
	GENERATED_BODY()
};

/**
 * Fragment owning the navigation element registered for a Mass entity.
 * The fragment is added to indicate that a Mass entity is relevant to the AI navigation system.
 * RegisterOrUpdate and Release are the only ways an element is registered or unregistered for a Mass entity;
 * UMassNavigationElementReleaser calls Release when the fragment leaves the entity.
 * @todo Split the throttle bookkeeping below into its own fragment so this one is the 16-byte ownership token
 *       the releaser and the relevance observers read.
 */
USTRUCT()
struct FMassNavigationRelevantFragment : public FMassFragment
{
	GENERATED_BODY()

	/** Registers Element for the entity when none is registered, otherwise updates the registered element in place. */
	UE_API void RegisterOrUpdate(UWorld* World, FNavigationElement&& Element);

	/** Unregisters the element when one is registered. */
	UE_API void Release(UWorld* World);

	bool IsRegistered() const
	{
		return Handle.IsValid();
	}

	const FNavigationElementHandle& GetHandle() const
	{
		return Handle;
	}

private:
	/** Valid iff an element with this handle is registered in the owning world's navigation repository. */
	FNavigationElementHandle Handle;

public:
	/** World transform at which navigation was last dirtied for this entity. Used to throttle updates from continuous movement. */
	FTransform LastDirtiedTransform = FTransform::Identity;

	/** Location of the last observed move, used together with LastSampledTimeSeconds to estimate speed and detect settling. */
	FVector LastSampledLocation = FVector::ZeroVector;

	/** World time (seconds) of the last observed move. */
	double LastSampledTimeSeconds = 0.;

	/** True while a delayed settle-check signal is in flight for this entity. */
	bool bSettleCheckScheduled = false;

	/** True while the throttle keeps the element out of the navmesh for motion; cleared once it is re-added or released for irrelevance. */
	bool bHeldOutForMotion = false;
};

#undef UE_API
