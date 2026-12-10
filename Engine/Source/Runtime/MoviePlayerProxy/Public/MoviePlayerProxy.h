// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include <atomic>

class IMoviePlayerProxyServer;

/**
 * This provides a mechanism to connect the engine (the client) to a movie player (the server).
 * 
 * Engine code can call BlockingStarted/Tick/Finished around blocking areas.
 * 
 * The movie player can call RegisterServer/UnregisterServer
 * so it can receive the calls from the engine.
 */ 
class FMoviePlayerProxy
{
public:
	/** Call this before doing a blocking operation on the game thread so that the movie player can activate. */
	static MOVIEPLAYERPROXY_API void BlockingStarted();
	/** Call this periodically during a blocking operation on the game thread. */
	static MOVIEPLAYERPROXY_API void BlockingTick();
	/** Call this once the blocking operation is done to shut down the movie player. */
	static MOVIEPLAYERPROXY_API void BlockingFinished();
	/** Call this to make sure the movie player is no longer running. */
	static MOVIEPLAYERPROXY_API void BlockingForceFinished();
	/** Call this to prevent the movie player from using the Slate thread. */
	static MOVIEPLAYERPROXY_API void SetIsSlateThreadAllowed(bool bInIsSlateThreadAllowed);
	/**
	 * True while a movie is presenting to the backbuffer off the game thread. Engine code that would
	 * otherwise draw on the game thread should treat this like rendering being suspended. Always false
	 * when no movie player is registered, so this is safe to call from anywhere on the game thread.
	 */
	static MOVIEPLAYERPROXY_API bool IsMovieOwningBackBuffer();

	/** True while the movie owns the screen and the game must not draw. False while a game lets itself draw underneath the movie (MoviePlayer.DetachedHoldExtraFrames or SetDetachedHoldDrawUnder). */
	static MOVIEPLAYERPROXY_API bool IsMovieBlockingViewportRedraw();

	/** True on the frame the movie hands the screen back to the game after the game drew underneath it (MoviePlayer.DetachedHoldExtraFrames), so that frame shows the game picture. */
	static MOVIEPLAYERPROXY_API bool IsMovieHandBackFrame();

	/** Stops the movie's loading thread drawing and waits for a draw in flight, e.g. so it can't draw into a backbuffer mid-resize or present while the RHI is suspended. Game thread only, nests, pair with ResumeRendering. */
	static MOVIEPLAYERPROXY_API void SuspendRendering();
	static MOVIEPLAYERPROXY_API void ResumeRendering();
	/** Any thread. */
	static MOVIEPLAYERPROXY_API bool IsRenderingSuspended();

	/** Call this to hook up a server. */
	static MOVIEPLAYERPROXY_API void RegisterServer(IMoviePlayerProxyServer* InServer);
	/** Call this to unregister the current server. */
	static MOVIEPLAYERPROXY_API void UnregisterServer();
	
private:
	/** Our current worker that handles blocks. */
	static IMoviePlayerProxyServer* Server;

	/** Kept here rather than in the server, so a resume pairs its suspend even if a server registers or unregisters in between. */
	static std::atomic<int32> SuspendCount;
};

/**
 * This is a helper class for FMoviePlayerProxy.
 * 
 * You can just add an instance of this somewhere like
 * FMoviePlayerProxyBlock MoviePlayerBlock;
 * 
 * It will automatically call FMoviePlayerProxy::BlockingStarted
 * and then call FMoviePlayerProxy::BlockingFinished when it goes out of scope.
 * 
 * You can also manually call Finish if you want to trigger this earlier.
 */
class FMoviePlayerProxyBlock
{
public:
	FMoviePlayerProxyBlock()
		: bIsBlockDone(false)
	{
		FMoviePlayerProxy::BlockingStarted();
	}

	~FMoviePlayerProxyBlock()
	{
		Finish();
	}

	/** Call this if you want to end the block before this object goes out of scope. */
	void Finish()
	{
		if (bIsBlockDone == false)
		{
			bIsBlockDone = true;
			FMoviePlayerProxy::BlockingFinished();
		}
	}

private:
	/** If false, then a block is still active and finish needs to be called.. */
	bool bIsBlockDone;
};


