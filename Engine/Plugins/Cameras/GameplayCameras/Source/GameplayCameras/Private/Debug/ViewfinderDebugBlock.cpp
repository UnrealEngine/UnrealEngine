// Copyright Epic Games, Inc. All Rights Reserved.

#include "Debug/ViewfinderDebugBlock.h"

#include "Debug/CameraDebugCategories.h"
#include "Debug/ViewfinderRenderer.h"

#if UE_GAMEPLAY_CAMERAS_DEBUG

namespace UE::Cameras
{

UE_DEFINE_CAMERA_DEBUG_BLOCK(FViewfinderDebugBlock)

FViewfinderDebugBlock::FViewfinderDebugBlock()
{
}

void FViewfinderDebugBlock::OnDebugDraw(const FCameraDebugBlockDrawParams& Params, FCameraDebugRenderer& Renderer)
{
	if (Params.IsCategoryActive(FCameraDebugCategories::Viewfinder))
	{
		FViewfinderRenderer::DrawViewfinder(Renderer, FViewfinderDrawElements::All);
	}
}

#ifdef WITH_SLATEIM

void FViewfinderDebugBlock::OnDebugSlateIMDraw(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& SlateIMAdapter)
{
	SlateIMAdapter.TitleRow(TEXT("Viewfinder"));
}

#endif // #ifdef WITH_SLATEIM

}  // namespace UE::Cameras

#endif  // UE_GAMEPLAY_CAMERAS_DEBUG

