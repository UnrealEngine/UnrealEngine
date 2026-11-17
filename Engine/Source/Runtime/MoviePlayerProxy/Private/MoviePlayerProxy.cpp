// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoviePlayerProxy.h"
#include "Modules/ModuleManager.h"
#include "MoviePlayerProxyServer.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, MoviePlayerProxy);

IMoviePlayerProxyServer* FMoviePlayerProxy::Server = nullptr;
std::atomic<int32> FMoviePlayerProxy::ViewportResizeSuspendCount(0);

void FMoviePlayerProxy::BlockingStarted()
{
	if (Server != nullptr)
	{
		Server->BlockingStarted();
	}
}

void FMoviePlayerProxy::BlockingTick()
{
	if (Server != nullptr)
	{
		Server->BlockingTick();
	}
}

void FMoviePlayerProxy::BlockingFinished()
{
}

void FMoviePlayerProxy::BlockingForceFinished()
{
	if (Server != nullptr)
	{
		Server->BlockingFinished();
	}
}

void FMoviePlayerProxy::SetIsSlateThreadAllowed(bool bInIsSlateThreadAllowed)
{
	if (Server != nullptr)
	{
		Server->SetIsSlateThreadAllowed(bInIsSlateThreadAllowed);
	}
}

bool FMoviePlayerProxy::IsMovieOwningBackBuffer()
{
	return (Server != nullptr) ? Server->IsMovieOwningBackBuffer() : false;
}

bool FMoviePlayerProxy::IsMovieBlockingViewportRedraw()
{
	return (Server != nullptr) ? Server->IsMovieBlockingViewportRedraw() : false;
}

bool FMoviePlayerProxy::IsMovieHandBackFrame()
{
	return (Server != nullptr) ? Server->IsMovieHandBackFrame() : false;
}

void FMoviePlayerProxy::SuspendRenderingForViewportResize()
{
	check(IsInGameThread());

	// Raised before the wait, so any draw or streamer tick that starts after this sees the pause.
	ViewportResizeSuspendCount.fetch_add(1);

	if (Server != nullptr)
	{
		Server->WaitForRenderingPausedForViewportResize();
	}
}

void FMoviePlayerProxy::ResumeRenderingAfterViewportResize()
{
	check(IsInGameThread());

	verify(ViewportResizeSuspendCount.fetch_sub(1) > 0);
}

bool FMoviePlayerProxy::IsRenderingSuspendedForViewportResize()
{
	return ViewportResizeSuspendCount.load() > 0;
}

void FMoviePlayerProxy::RegisterServer(IMoviePlayerProxyServer* InServer)
{
	Server = InServer;
}

void FMoviePlayerProxy::UnregisterServer()
{
	Server = nullptr;
}
