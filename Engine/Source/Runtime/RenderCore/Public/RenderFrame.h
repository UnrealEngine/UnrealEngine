// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

class FRHICommandListImmediate;

namespace UE::RenderCore
{
	struct FPresentViewportRequest;
}

namespace UE::RenderFrame
{
	/** Scene work rendered by a render frame before its composite. Implemented by the scene renderer. */
	struct IRenderFrameScene
	{
		virtual ~IRenderFrameScene() = default;

		/**
		 * Called once before the frame's renders. Returns how many frames the scene wants to render; the render frame renders
		 * the most any scene wants, and only one when bAllowMultipleFrames is false.
		 */
		virtual int32 BeginRenderFrames_RenderThread(FRHICommandListImmediate& RHICmdList, bool bAllowMultipleFrames)
		{
			return 1;
		}

		/** Renders frame FrameIndex of NumFrames. A scene that only needs one render renders frame 0, and later frames reuse its output. */
		virtual void Render_RenderThread(FRHICommandListImmediate& RHICmdList, int32 FrameIndex, int32 NumFrames) = 0;

		/** Called once after the last frame's composite. */
		virtual void EndRenderFrames_RenderThread(FRHICommandListImmediate& RHICmdList)
		{
		}
	};

	/** Composites windows into their back buffers. Implemented by the UI renderer, which composites and never presents. */
	struct IRenderFrameComposite
	{
		virtual ~IRenderFrameComposite() = default;

		/** Composites every window and calls Present for each one, which presents it before returning. */
		virtual void Composite_RenderThread(FRHICommandListImmediate& RHICmdList, TFunctionRef<void(const UE::RenderCore::FPresentViewportRequest&)> Present) = 0;
	};

	/** One game tick's render work, built and submitted by the game thread and executed one or more times on the render thread. */
	struct FRenderFrame
	{
		// @todo RenderFrame: nothing adds scenes yet; scene renders move here once renderers are built on the render thread.
		TArray<TUniquePtr<IRenderFrameScene>> Scenes;

		TUniquePtr<IRenderFrameComposite> Composite;

		/** Whether the scenes may render more than one frame this tick. The scenes decide how many on the render thread. */
		// @todo RenderFrame: always false until scene renders can run more than one frame per tick.
		bool bAllowMultipleFrames = false;

		bool IsEmpty() const
		{
			return Scenes.IsEmpty() && !Composite;
		}
	};

	/** Enqueues Frame for execution on the render thread. An empty frame is not enqueued. */
	RENDERCORE_API void SubmitRenderFrame(FRenderFrame&& Frame);

	/** Renders the scenes, then composites and presents, for each frame the scenes render. Render thread only. */
	RENDERCORE_API void ExecuteRenderFrame_RenderThread(FRHICommandListImmediate& RHICmdList, FRenderFrame& Frame);

	/** When a builder starts capturing render commands. */
	// @todo RenderFrame: builders do not capture render commands yet.
	enum class ERenderFrameCapture : uint8
	{
		/** From its construction. */
		Immediately,

		/** From its first step, so a builder scoped around work that may render nothing holds nothing back. */
		FromFirstStep,
	};

	/** Builds a render frame on the game thread. Code that renders appends its work to the frame being built around it; the builder's owner submits it. */
	// @todo RenderFrame: nothing appends to the frame yet; viewport draws' scene renders join it once they can be deferred.
	class FRenderFrameBuilder
	{
	public:
		explicit FRenderFrameBuilder(ERenderFrameCapture Capture = ERenderFrameCapture::Immediately)
		{
		}

		UE_NONCOPYABLE(FRenderFrameBuilder);

		/** Returns the frame. The builder must not be used afterwards. */
		[[nodiscard]] FRenderFrame Finish()
		{
			return MoveTemp(Frame);
		}

	private:
		FRenderFrame Frame;
	};
}
