// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debug/CameraNodeEvaluatorDebugBlock.h"

#include "Core/CameraNode.h"
#include "Debug/CameraDebugRenderer.h"
#include "HAL/IConsoleManager.h"

#if UE_GAMEPLAY_CAMERAS_DEBUG

namespace UE::Cameras
{

FString GGameplayCamerasDebugNodeTreeFilter;
static FAutoConsoleVariableRef CVarGameplayCamerasDebugNodeTreeFilter(
	TEXT("GameplayCameras.Debug.NodeTree.Filter"),
	GGameplayCamerasDebugNodeTreeFilter,
	TEXT("(Default: "". Filters the debug camera node tree by node name/type."));

UE_DEFINE_CAMERA_DEBUG_BLOCK(FCameraNodeEvaluatorDebugBlock)

FCameraNodeEvaluatorDebugBlock::FCameraNodeEvaluatorDebugBlock()
{
}

FCameraNodeEvaluatorDebugBlock::FCameraNodeEvaluatorDebugBlock(TObjectPtr<const UCameraNode> InCameraNode)
{
	NodeClassName = (InCameraNode ? InCameraNode->GetClass()->GetName() : TEXT("<no node>"));
}

void FCameraNodeEvaluatorDebugBlock::OnDebugDraw(const FCameraDebugBlockDrawParams& Params, FCameraDebugRenderer& Renderer)
{
	// Only show the name/type of this node, along with extra info (in the attached blocks) if we
	// are in the "nodetree" debug mode, and we're not filtering this node out.
	const bool bDoDebugDraw = (
			GGameplayCamerasDebugNodeTreeFilter.IsEmpty() ||
			NodeClassName.Contains(GGameplayCamerasDebugNodeTreeFilter));
	if (bDoDebugDraw)
	{
		Renderer.AddText(TEXT("{cam_passive}[%s]{cam_default} "), *NodeClassName);
	}
	else
	{
		Renderer.SkipAttachedBlocks();
	}
}

#ifdef WITH_SLATEIM

void FCameraNodeEvaluatorDebugBlock::OnDebugSlateIMDraw(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& SlateIMAdapter)
{
	const FCameraDebugColors& Colors = FCameraDebugColors::Get();

	SlateIMAdapter.RawTableRow(NodeClassName, TEXT(""), TEXT(""), Colors.Passive);

	TArrayView<FCameraDebugBlock*> ChildrenView(GetChildren());
	TArrayView<FCameraDebugBlock*> AttachmentView(GetAttachments());

	if (ChildrenView.Num() > 0 || AttachmentView.Num() > 0)
	{
		if (SlateIMAdapter.BeginTableRowChildren())
		{
			DebugSlateIMDrawChildren(Params, SlateIMAdapter);
		}
		SlateIMAdapter.EndTableRowChildren();
	}
}

#endif

void FCameraNodeEvaluatorDebugBlock::OnSerialize(FArchive& Ar)
{
	Ar << NodeClassName;
}

}  // namespace UE::Cameras

#endif  // UE_GAMEPLAY_CAMERAS_DEBUG

