// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CanvasTypes.h"
#include "RenderGraphBuilder.h"

class FCanvasRenderContext
{
public:
	ENGINE_API FCanvasRenderContext(FRDGBuilder& InGraphBuilder, const FRenderTarget* InRenderTarget, FIntRect InViewportRect, FIntRect InScissorRect, bool bScaledToRenderTarget, int16 InSliceIndex = -1);

	template <typename ExecuteLambdaType, typename ParameterStructType>
	void AddPass(FRDGEventName&& PassName, const ParameterStructType* PassParameters, ExecuteLambdaType&& ExecuteLambda)
	{
		GraphBuilder.AddPass(Forward<FRDGEventName>(PassName), PassParameters, ERDGPassFlags::Raster,
			[LocalScissorRect = ScissorRect, LocalViewportRect = ViewportRect, LocalExecuteLambda = Forward<ExecuteLambdaType&&>(ExecuteLambda)](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(static_cast<float>(LocalViewportRect.Min.X), static_cast<float>(LocalViewportRect.Min.Y), 0.0f, static_cast<float>(LocalViewportRect.Max.X), static_cast<float>(LocalViewportRect.Max.Y), 1.0f);

			if (LocalScissorRect.Area() > 0)
			{
				RHICmdList.SetScissorRect(true, static_cast<uint32>(LocalScissorRect.Min.X), static_cast<uint32>(LocalScissorRect.Min.Y), static_cast<uint32>(LocalScissorRect.Max.X), static_cast<uint32>(LocalScissorRect.Max.Y));
			}
		
			LocalExecuteLambda(RHICmdList);
		});
	}

	template <typename ExecuteLambdaType>
	void AddPass(FRDGEventName&& PassName, ExecuteLambdaType&& ExecuteLambda)
	{
		FRenderTargetParameters* PassParameters = GraphBuilder.AllocParameters<FRenderTargetParameters>();
		PassParameters->RenderTargets[0] = FRenderTargetBinding(RenderTarget, ERenderTargetLoadAction::ELoad, /*MipIndex*/0, SliceIndex);
		AddPass(Forward<FRDGEventName&&>(PassName), PassParameters, Forward<ExecuteLambdaType&&>(ExecuteLambda));
	}

	template <typename T, typename... TArgs>
	T* Alloc(TArgs&&... Args)
	{
		return GraphBuilder.AllocObject<T>(Forward<TArgs&&>(Args)...);
	}

	template <typename T>
	void DeferredRelease(TSharedPtr<T>&& Ptr)
	{
		// Hold the reference until completion of the graph.
		Alloc<TSharedPtr<T>>(Forward<TSharedPtr<T>&&>(Ptr));
	}

	template <typename T>
	void DeferredDelete(const T* Ptr)
	{
		struct FDeleter
		{
			FDeleter(const T* InPtr)
				: Ptr(InPtr)
			{}

			~FDeleter()
			{
				delete Ptr;
			}

			const T* Ptr;
		};

		Alloc<FDeleter>(Ptr);
	}

	FRDGTextureRef GetRenderTarget() const
	{
		return RenderTarget;
	}

	FIntRect GetViewportRect() const
	{
		return ViewportRect;
	}

	FIntRect GetScissorRect() const
	{
		return ScissorRect;
	}

	int16 GetSliceIndex() const
	{
		return SliceIndex;
	}

	FRDGBuilder& GraphBuilder;

private:
	FRDGTextureRef RenderTarget;
	FIntRect ViewportRect;
	FIntRect ScissorRect;
	int16 SliceIndex;
};

/**
 * The render commands of one canvas flush, recorded on the game thread. The resources the commands use are released
 * on the render thread when the batch is destroyed.
 */
class FCanvasRenderBatch
{
public:
	using RenderCommandFunction = TFunction<void(FCanvasRenderContext&)>;
	using ReleaseCommandFunction = TFunction<void()>;

	FCanvasRenderBatch() = default;
	ENGINE_API ~FCanvasRenderBatch();

	UE_NONCOPYABLE(FCanvasRenderBatch);

	/** Renders the commands onto the canvas's render target. Render thread only. */
	ENGINE_API void Render_RenderThread(FRHICommandListImmediate& RHICmdList) const;

private:
	friend class FCanvasRenderThreadScope;

	/** Only render: a command never releases what it uses. */
	TArray<RenderCommandFunction> RenderCommands;
	TArray<ReleaseCommandFunction> ReleaseCommands;
	const FRenderTarget* RenderTarget = nullptr;
	FIntRect ViewRect;
	FIntRect ScissorRect;
	int16 SliceIndex = -1;
	bool bScaledToRenderTarget = false;
};

class FCanvasRenderThreadScope
{
public:
	/** Enqueues a single render of the recorded commands when the scope ends. */
	ENGINE_API FCanvasRenderThreadScope(const FCanvas& Canvas);

	ENGINE_API ~FCanvasRenderThreadScope();

	UE_NONCOPYABLE(FCanvasRenderThreadScope);

	/** The command must not release anything it uses; release through DeferredDelete or DeferredRelease. */
	void EnqueueRenderCommand(FCanvasRenderBatch::RenderCommandFunction&& Lambda)
	{
		Batch->RenderCommands.Add(MoveTemp(Lambda));
	}

	template <typename ExecuteLambdaType>
	void AddPass(const TCHAR* PassName, ExecuteLambdaType&& Lambda)
	{
		EnqueueRenderCommand(
			[PassName, InLambda = Forward<ExecuteLambdaType&&>(Lambda)]
		(FCanvasRenderContext& RenderContext)
		{
			RenderContext.AddPass(RDG_EVENT_NAME("%s", PassName), InLambda);
		});
	}

	/** Deletes Ptr on the render thread after the last render of the recorded commands. */
	template <typename T>
	void DeferredDelete(const T* Ptr)
	{
		Batch->ReleaseCommands.Add([Ptr]()
		{
			delete Ptr;
		});
	}

	/** Holds a reference to Ptr until after the last render of the recorded commands, then drops it on the render thread. */
	template <typename T>
	void DeferredRelease(TSharedPtr<T> Ptr)
	{
		Batch->ReleaseCommands.Add([Ptr = MoveTemp(Ptr)]() mutable
		{
			Ptr.Reset();
		});
	}

private:
	const FCanvas& Canvas;
	TUniquePtr<FCanvasRenderBatch> Batch;
};
