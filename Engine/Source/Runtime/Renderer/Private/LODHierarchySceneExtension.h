// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "PrimitiveComponentId.h"
#include "SceneExtensions.h"

class FPrimitiveSceneInfo;
class FSceneViewState;
class FViewInfo;
struct FHLODSceneNodeVisibilityState;

namespace UE::Tasks
{
	class FTaskEvent;
}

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

	bool IsActive() const { return (SceneNodes.Num() > 0); }

	/** Updates the per-view HLOD visibility and fading state from the hierarchy. */
	void UpdateVisibilityStates(FViewInfo& View, UE::Tasks::FTaskEvent& FlushCachedShadowsTaskEvent);

	/** Resets the per-view HLOD visibility state. */
	void ClearVisibilityState(FViewInfo& View);

private:
	friend class FLODHierarchySceneExtensionUpdater;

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

	/** Recursive state updates */
	void ApplyNodeFadingToChildren(FSceneViewState* ViewState, FLODSceneNode& Node, FHLODSceneNodeVisibilityState& NodeVisibility, const bool bIsFading, const bool bIsFadingOut);
	void HideNodeChildren(FSceneViewState* ViewState, FLODSceneNode& Node);
};
