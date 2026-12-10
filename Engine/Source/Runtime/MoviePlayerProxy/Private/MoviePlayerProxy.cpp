// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MoviePlayerProxy.h"
#include "Modules/ModuleManager.h"
#include "MoviePlayerProxyServer.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, MoviePlayerProxy);

IMoviePlayerProxyServer* FMoviePlayerProxy::Server = nullptr;
std::atomic<int32> FMoviePlayerProxy::SuspendCount(0);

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

void FMoviePlayerProxy::SuspendRendering()
{
	check(IsInGameThread());

	// Raised before the wait, so any draw or streamer tick that starts after this sees the pause.
	SuspendCount.fetch_add(1);

	if (Server != nullptr)
	{
		Server->WaitForRenderingSuspended();
	}
}

void FMoviePlayerProxy::ResumeRendering()
{
	check(IsInGameThread());

	verify(SuspendCount.fetch_sub(1) > 0);
}

bool FMoviePlayerProxy::IsRenderingSuspended()
{
	return SuspendCount.load() > 0;
}

void FMoviePlayerProxy::RegisterServer(IMoviePlayerProxyServer* InServer)
{
	Server = InServer;
}

void FMoviePlayerProxy::UnregisterServer()
{
	Server = nullptr;
}
