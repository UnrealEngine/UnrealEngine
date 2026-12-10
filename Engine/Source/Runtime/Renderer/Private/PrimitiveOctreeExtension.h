// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/GenericOctree.h"
#include "SceneExtensions.h"
#include "ScenePrimitiveDataRenderer.h"

class FPrimitiveOctree;

/**
 * The per-element payload stored in the primitive octree.
 * TODO: Rename to FPrimitiveOctreePayload
 */
class FPrimitiveSceneInfoCompact
{
public:
	FPrimitiveSceneInfo* PrimitiveSceneInfo;
	FPrimitiveSceneProxy* Proxy;
	FCompactBoxSphereBounds Bounds;
	float MinDrawDistance;
	float MaxDrawDistance;
	SceneData::FPrimitiveId ScenePrimitiveId;
	FPrimitiveFlagsCompact PrimitiveFlagsCompact;

	FPrimitiveSceneInfoCompact(const FScenePrimitiveDataRenderer& PrimitiveData, SceneData::FPrimitiveId InScenePrimitiveId);
	FPrimitiveSceneInfoCompact() = default;
};

/** Defines how the primitive is stored in the primitive octree. */
struct FPrimitiveOctreeSemantics
{
	/** The V2 semantics form: element id callbacks receive the octree instance, which carries the mutation context. */
	using FOctree = FPrimitiveOctree;

	/** Note: this is coupled to shadow gather task granularity, see r.ParallelGatherShadowPrimitives. */
	enum { MaxElementsPerLeaf = 256 };
	enum { MinInclusiveElementsPerNode = 7 };
	enum { MaxNodeDepth = 12 };

	typedef FDefaultAllocator ElementAllocator;

	inline static const FCompactBoxSphereBounds& GetBoundingBox(const FPrimitiveSceneInfoCompact& PrimitiveSceneInfoCompact)
	{
		return PrimitiveSceneInfoCompact.Bounds;
	}

	inline static bool AreElementsEqual(const FPrimitiveSceneInfoCompact& A, const FPrimitiveSceneInfoCompact& B)
	{
		return A.PrimitiveSceneInfo == B.PrimitiveSceneInfo;
	}

	inline static void ApplyOffset(FPrimitiveSceneInfoCompact& Element, FVector Offset)
	{
		Element.Bounds.Origin += Offset;
	}

	static void SetElementId(FOctree& Octree, const FPrimitiveSceneInfoCompact& Element, FOctreeElementId2 Id);
};

struct FPrimitiveOctreeMutationContext;

/**
 * The scene's primitive octree.
 */
class FPrimitiveOctree : public TOctree2<FPrimitiveSceneInfoCompact, FPrimitiveOctreeSemantics>
{
public:
	using TOctree2<FPrimitiveSceneInfoCompact, FPrimitiveOctreeSemantics>::TOctree2;

	FPrimitiveOctreeMutationContext* MutationContext = nullptr;
};

/**
 * Owns and manages updates for the scene primitive octree and associated per-primitive data.
 */
class FPrimitiveOctreeExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FPrimitiveOctreeExtension);

	friend class FPrimitiveOctreeExtensionUpdater;

public:
	FPrimitiveOctreeExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	virtual ISceneExtensionUpdater* CreateUpdater() override;

	/** The octree, in the scene's synchronization domain: all access goes through tracked views. */
	SceneData::TResource<FPrimitiveOctree> Octree;

	/**
	 * The octree element of each primitive. Invalid if not in the octree.
	 */
	FScenePrimitiveData::TDataArrayDirect<FOctreeElementId2> ElementIds;

	/** Rebuilds the octree with all element bounds offset; render thread, outside the scene update. */
	void ApplyWorldOffset(const FVector& InOffset);

	SIZE_T GetAllocatedSize() const { return Octree.GetReadView()->GetSizeBytes(); }
};
