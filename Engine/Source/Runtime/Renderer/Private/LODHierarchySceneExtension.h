// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "PrimitiveComponentId.h"
#include "SceneExtensions.h"
#include "ScenePrivateBase.h"

class FPrimitiveSceneInfo;
class FSceneViewState;
class FViewInfo;
struct FHLODSceneNodeVisibilityState;

/**
 * Tracks the HLOD (massive LOD) scene hierarchy: primitives with a LODParentComponentId are linked as children
 * of their parent's node. Visibility computes per-view HLOD transition/fading state from the hierarchy.
 * Hierarchy lifecycle is driven entirely by the extension updater from the scene change sets.
 */
class FLODHierarchySceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FLODHierarchySceneExtension);

public:
	FLODHierarchySceneExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& InScene) { return true; }
	virtual ISceneExtensionUpdater* CreateUpdater() override;
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;

	bool IsActive() const { return (SceneNodes.Num() > 0); }

private:
	friend class FLODHierarchySceneExtensionUpdater;
	friend class FLODHierarchySceneExtensionRenderer;

	/** Information about the primitives that are attached together. */
	struct FLODSceneNode
	{
		/** Children scene infos. */
		TArray<FPrimitiveSceneInfo*> ChildrenSceneInfos;

		/** The primitive. */
		FPrimitiveSceneInfo* SceneInfo = nullptr;

		void AddChild(FPrimitiveSceneInfo* NewChild)
		{
			if (NewChild)
			{
				ChildrenSceneInfos.AddUnique(NewChild);
			}
		}

		void RemoveChild(FPrimitiveSceneInfo* ChildToDelete)
		{
			if (ChildToDelete)
			{
				ChildrenSceneInfos.Remove(ChildToDelete);
			}
		}
	};

	/** The LOD groups in the scene.  The map key is the current primitive who has children. */
	TMap<FPrimitiveComponentId, FLODSceneNode> SceneNodes;

	void AddChildNode(FPrimitiveComponentId ParentId, FPrimitiveSceneInfo* ChildSceneInfo);
	void RemoveChildNode(FPrimitiveComponentId ParentId, FPrimitiveSceneInfo* ChildSceneInfo);
	void UpdateNodeSceneInfo(FPrimitiveComponentId NodeId, FPrimitiveSceneInfo* SceneInfo);
};

/**
 * Per-render HLOD state. Computes the per-view HLOD visibility and fading state from the hierarchy during visibility, recording
 * the nodes whose visible contents changed so shadow setup can flush their cached shadow maps where the write access already exists.
 */
class FLODHierarchySceneExtensionRenderer : public ISceneExtensionRenderer
{
	DECLARE_SCENE_EXTENSION_RENDERER(FLODHierarchySceneExtensionRenderer, FLODHierarchySceneExtension);

public:
	FLODHierarchySceneExtensionRenderer(FSceneRendererBase& InSceneRenderer, FLODHierarchySceneExtension& InExtension)
		: ISceneExtensionRenderer(InSceneRenderer)
		, Extension(InExtension)
	{
	}

	virtual void PreVisibilityTasks(FRDGBuilder& GraphBuilder) override;
	virtual void PostRender(FRDGBuilder& GraphBuilder) override;

	bool IsActive() const { return Extension.IsActive(); }

	/** Updates the per-view HLOD visibility and fading state from the hierarchy. ViewIndex indexes the view family's AllViews; each view's visibility packet only touches its own view's state. */
	void UpdateVisibilityStates(FViewInfo& View, int32 ViewIndex);

	/** Resets the per-view HLOD visibility state. */
	void ClearVisibilityState(FViewInfo& View);

	/**
	 * Invalidates the cached shadow maps of every node any view marked, consuming the marks. Requires write access to the CSM cached shadow maps.
	 * Shadow setup calls this before deciding cache modes; PostRender flushes whatever is left, so a render that skips dynamic shadow setup
	 * (hit proxies, the show flag off) does not drop the transitions the visibility update already committed to the view state.
	 */
	void FlushCachedShadowMaps();

private:
	using FLODSceneNode = FLODHierarchySceneExtension::FLODSceneNode;

	/** Recursive state updates */
	void ApplyNodeFadingToChildren(FSceneViewState* ViewState, FLODSceneNode& Node, FHLODSceneNodeVisibilityState& NodeVisibility, const bool bIsFading, const bool bIsFadingOut);
	void HideNodeChildren(FSceneViewState* ViewState, FLODSceneNode& Node);

	FLODHierarchySceneExtension& Extension;
	// TODO: SceneRenderingAllocator for the masks once FFilter terms accept masks on other allocators.
	TArray<FScenePrimitiveDirtyArray, SceneRenderingAllocator> FlushPrimitivesPerView;
};
