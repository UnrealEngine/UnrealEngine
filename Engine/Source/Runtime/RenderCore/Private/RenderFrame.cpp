// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderFrame.h"
#include "PresentViewport.h"
#include "RHICommandList.h"
#include "RenderingThread.h"

namespace UE::RenderFrame
{
	static void CompositeAndPresent_RenderThread(FRHICommandListImmediate& RHICmdList, IRenderFrameComposite& Composite)
	{
		Composite.Composite_RenderThread(RHICmdList, [&RHICmdList](const UE::RenderCore::FPresentViewportRequest& Request)
		{
			UE::RenderCore::PresentViewport_RenderThread(RHICmdList, Request);
		});
	}
}

void UE::RenderFrame::SubmitRenderFrame(FRenderFrame&& Frame)
{
	if (Frame.IsEmpty())
	{
		return;
	}

	ENQUEUE_RENDER_COMMAND(ExecuteRenderFrame)([Frame = MoveTemp(Frame)](FRHICommandListImmediate& RHICmdList) mutable
	{
		ExecuteRenderFrame_RenderThread(RHICmdList, Frame);
	});
}

void UE::RenderFrame::ExecuteRenderFrame_RenderThread(FRHICommandListImmediate& RHICmdList, FRenderFrame& Frame)
{
	int32 NumFrames = 1;
	for (const TUniquePtr<IRenderFrameScene>& Scene : Frame.Scenes)
	{
		NumFrames = FMath::Max(NumFrames, Scene->BeginRenderFrames_RenderThread(RHICmdList, Frame.bAllowMultipleFrames));
	}

	if (!Frame.bAllowMultipleFrames)
	{
		NumFrames = 1;
	}

	for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
	{
		for (const TUniquePtr<IRenderFrameScene>& Scene : Frame.Scenes)
		{
			Scene->Render_RenderThread(RHICmdList, FrameIndex, NumFrames);
		}

		if (Frame.Composite)
		{
			CompositeAndPresent_RenderThread(RHICmdList, *Frame.Composite);
		}
	}

	for (const TUniquePtr<IRenderFrameScene>& Scene : Frame.Scenes)
	{
		Scene->EndRenderFrames_RenderThread(RHICmdList);
	}
}
