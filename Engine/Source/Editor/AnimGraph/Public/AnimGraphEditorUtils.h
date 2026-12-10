// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"

class UAnimBlueprint;
class UEdGraph;
class UEdGraphNode;
class UPoseWatch;

// Animation-graph editor utility functions (anim-graph-node aware; see AnimationEditorUtils in UnrealEd for the asset-level utilities)
namespace AnimationEditorUtils
{
	// The following functions are used to fix subgraph arrays for assets
	void RegenerateSubGraphArrays(UAnimBlueprint* Blueprint);
	void RegenerateGraphSubGraphs(UAnimBlueprint* OwningBlueprint, UEdGraph* GraphToFix);
	void FindChildGraphsFromNodes(UEdGraph* GraphToSearch, TArray<UEdGraph*>& ChildGraphs);

	// Is the supplied UEdGraph an Animation Graph
	bool IsAnimGraph(UEdGraph* Graph);

	void SetPoseWatch(UPoseWatch* PoseWatch, UAnimBlueprint* AnimBlueprintIfKnown = nullptr);
	ANIMGRAPH_API UPoseWatch* FindPoseWatchForNode(const UEdGraphNode* Node, UAnimBlueprint* AnimBlueprintIfKnown = nullptr);
	ANIMGRAPH_API UPoseWatch* MakePoseWatchForNode(UAnimBlueprint* AnimBlueprint, UEdGraphNode* Node);
	void RemovePoseWatchFromNode(UEdGraphNode* Node, UAnimBlueprint* AnimBlueprint);
	void RemovePoseWatchesFromGraph(UAnimBlueprint* AnimBlueprint, class UEdGraph* Graph);
} // namespace AnimationEditorUtils
