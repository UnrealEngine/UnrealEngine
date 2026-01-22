// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderCommandStateStream.h"

#if WITH_STATE_STREAM

#include "RenderCommandFence.h"
#include "RenderingThread.h"
#include "StateStream.h"
#include "StateStreamCreator.h"
#include "StateStreamDebugRenderer.h"
#include "StateStreamManagerImpl.h"

////////////////////////////////////////////////////////////////////////////////////////////////////

class FRenderCommandStateStream : public IStateStream
{
public:
	FRenderCommandStateStream(FSceneInterface& InScene)
	{
		// TODO: Flush
		//FRenderCommandFence Fence;
		//Fence.BeginFence();
		//Fence.Wait(false);
	}

	virtual void Game_BeginTick() override
	{
	}
	virtual void Game_EndTick(StateStreamTime AbsoluteTime) override
	{
	}
	virtual void Game_Exit() override
	{
	}
	virtual void* Game_GetVoidPointer() override
	{
		return this;
	}
	virtual void Game_DebugRender(IStateStreamDebugRenderer& Renderer)
	{
		TStringBuilder<1024> DebugLine;
		DebugLine.Appendf(TEXT("State stream : [%s]"), GetDebugName());
		Renderer.DrawText(*DebugLine, FColor::Orange);
	}

	virtual void Render_Update(StateStreamTime AbsoluteTime) override
	{
	}
	virtual void Render_PostUpdate() override
	{
	}
	virtual void Render_Exit() override
	{
	}
	virtual void Render_GarbageCollect() override
	{
	}
	virtual void Render_Enable(bool Enable) override
	{
	}
	virtual uint32 GetId() override
	{
		return RenderCommandStateStreamId;
	}
	virtual const TCHAR* GetDebugName() override { return TEXT("RenderCommand"); }

	enum { Id = RenderCommandStateStreamId };

	//TMap<FString,uint32> DebugElementsCounts;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

bool RenderCommandStateStream_AddCommand(TUniqueFunction<void(FRHICommandListImmediate&)>& Function, const FRenderCommandTag& Tag)
{
	if (IsInGameThread() || IsInParallelGameThread())
	{
		//if (RenderCommandStateStream_AddCommand(Function, Tag))
		//	return;
		FStateStreamManagerImpl::GetDebugRenderCommands().AddDebugElements(Tag.GetName(), 1);

		// These should be added to current tick of RenderCommandStateStream

	}
	else // if (GRenderingThreadHeartbeat != FRunnableThread::GetRunnableThread())
	{
		// These can be called in between game ticks but still needs to be in sync with ticks.. will need to queue up separately
		// and inject to beginning of next tick when begin?

		// Things that could end up here
		//   GRenderingThreadHeartbeat (FDefaultGameMoviePlayer, etc)
		//   AsyncPackage2 loading (FMaterialShaderMap, FTextureReference, etc)
		//   FSlateRHIRenderer::ReleaseDrawBuffer
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

STATESTREAM_CREATOR_INSTANCE(FRenderCommandStateStream)

////////////////////////////////////////////////////////////////////////////////////////////////////

#endif
