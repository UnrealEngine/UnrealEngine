// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "MeshBatch.h"
#include "RenderGraphDefinitions.h"
#include "SceneManagement.h"
#include "SceneRenderingAllocator.h"

class FGPUScenePrimitiveCollector;
class FElementDrawer;
class FInstanceCullingManager;
class FViewInfo;
struct FScreenPassRenderTarget;
struct FScreenPassTexture;

/**
 * One element drawer per view, indexed like views. Views without one have a null entry.
 */
using FElementDrawerArray = TArray<FElementDrawer*, SceneRenderingAllocator>;

/**
 * A primitive draw interface that supports simple elements and meshes, allocates on the SceneRenderingAllocator, and is drawn manually by the owner to an RT of choice.
 */
class FElementDrawer : public FRendererSimpleElementCollector
{
public:
	explicit FElementDrawer(FViewInfo& View);

	/** Returns the view's element drawer in ElementDrawers, indexed by its SceneRendererPrimaryViewId, and creates it on first use. It lives as long as the view. */
	static FElementDrawer& GetOrCreate(FElementDrawerArray& ElementDrawers, FViewInfo& View);

	/** Returns the view's element drawer created by GetOrCreate, or null. */
	static FElementDrawer* Find(const FElementDrawerArray& ElementDrawers, const FViewInfo& View);

	/** Drawn meshes get a dynamic primitive slot in GPUScene, so they must be drawn on the rendering thread before the view's dynamic primitives are uploaded. */
	virtual int32 DrawMesh(const FMeshBatch& Mesh) override;

	bool HasAnyMeshes() const { return !Meshes.IsEmpty(); }
	bool HasMeshes(ESceneDepthPriorityGroup DepthPriorityGroup) const
	{
		check(DepthPriorityGroup < SDPG_MAX);
		return bHasMeshes[DepthPriorityGroup];
	}
	TConstArrayView<FMeshBatch> GetMeshes() const { return Meshes; }

private:
	FGPUScenePrimitiveCollector& DynamicPrimitiveCollector;
	ERHIFeatureLevel::Type FeatureLevel;
	TArray<FMeshBatch, SceneRenderingAllocator> Meshes;
	bool bHasMeshes[SDPG_MAX] = {};
};

/**
 * Renders an element drawer into Output with View: SDPG_World primitives, then SDPG_Foreground primitives on top.
 * WorldDepth, if given, is what SDPG_World primitives are depth tested against. It must match Output's extent and sample count.
 * InstanceCullingManager is needed to draw meshes; without it, meshes are skipped.
 */
void AddElementDrawerPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FElementDrawer& ElementDrawer,
	const FScreenPassRenderTarget& Output,
	FRDGTextureRef WorldDepth = nullptr,
	FInstanceCullingManager* InstanceCullingManager = nullptr);

/**
 * Renders an element drawer's simple elements into a new view-sized texture at render resolution, cleared to transparent: linear premultiplied
 * 8-bit RGBA with coverage in alpha, the view at the texture's origin. SDPG_World primitives are depth tested against a copy of the view's scene depth
 * when the render keeps it, so the scene occludes them as it does in the authoring overlay.
 */
FScreenPassTexture RenderElementDrawerToOverlay(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FElementDrawer& ElementDrawer, const TCHAR* Name);
