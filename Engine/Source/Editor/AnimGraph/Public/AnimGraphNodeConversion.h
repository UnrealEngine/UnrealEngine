// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#define UE_API ANIMGRAPH_API

class UAnimGraphNode_AimOffsetLookAt;
class UAnimGraphNode_BlendSpaceEvaluator;
class UAnimGraphNode_BlendSpaceGraph;
class UAnimGraphNode_BlendSpacePlayer;
class UAnimGraphNode_PoseBlendNode;
class UAnimGraphNode_PoseByName;
class UAnimGraphNode_RotationOffsetBlendSpace;
class UAnimGraphNode_RotationOffsetBlendSpaceGraph;
class UAnimGraphNode_SequenceEvaluator;
class UAnimGraphNode_SequencePlayer;

/**
 * Each conversion replaces the node in its graph, keeps its common state and shared pin data, and returns the new node; null when the node has no asset.
 * The caller owns the transaction and the structural-modify of the blueprint.
 */
namespace UE::AnimGraph
{
	UE_API UAnimGraphNode_SequenceEvaluator* ConvertToSequenceEvaluator(UAnimGraphNode_SequencePlayer& OldNode);
	UE_API UAnimGraphNode_SequencePlayer* ConvertToSequencePlayer(UAnimGraphNode_SequenceEvaluator& OldNode);
	UE_API UAnimGraphNode_BlendSpaceEvaluator* ConvertToBlendSpaceEvaluator(UAnimGraphNode_BlendSpacePlayer& OldNode);
	UE_API UAnimGraphNode_BlendSpacePlayer* ConvertToBlendSpacePlayer(UAnimGraphNode_BlendSpaceEvaluator& OldNode);
	UE_API UAnimGraphNode_BlendSpaceGraph* ConvertToBlendSpaceGraph(UAnimGraphNode_BlendSpacePlayer& OldNode);
	UE_API UAnimGraphNode_PoseBlendNode* ConvertToPoseBlender(UAnimGraphNode_PoseByName& OldNode);
	UE_API UAnimGraphNode_PoseByName* ConvertToPoseByName(UAnimGraphNode_PoseBlendNode& OldNode);
	UE_API UAnimGraphNode_AimOffsetLookAt* ConvertToAimOffsetLookAt(UAnimGraphNode_RotationOffsetBlendSpace& OldNode);
	UE_API UAnimGraphNode_RotationOffsetBlendSpace* ConvertToAimOffsetSimple(UAnimGraphNode_AimOffsetLookAt& OldNode);
	UE_API UAnimGraphNode_RotationOffsetBlendSpaceGraph* ConvertToAimOffsetGraph(UAnimGraphNode_RotationOffsetBlendSpace& OldNode);
}

#undef UE_API
