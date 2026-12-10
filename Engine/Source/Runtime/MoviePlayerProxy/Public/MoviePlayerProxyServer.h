// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

/**
 * Implement this interface if you want to handle what happens when the engine interacts
 * with the MoviePlayer, etc when the game thread is blocked.
 */
class IMoviePlayerProxyServer
{
public:
	/** Called before doing a blocking operation on the game thread occurs so that the movie player can activate. */
	virtual void BlockingStarted() = 0;
	/** Called periodically during a blocking operation on the game thread. */
	virtual void BlockingTick() = 0;
	/** Called once the blocking operation is done to shut down the movie player.*/
	virtual void BlockingFinished() = 0;
	/** Call this to prevent the movie player from using the Slate thread. */
	virtual void SetIsSlateThreadAllowed(bool bInIsSlateThreadAllowed) = 0;
	/**
	 * True while a movie is presenting to the backbuffer off the game thread, so the game thread must not
	 * draw or the two will fight over it. Unlike a blocking load this can be true while the game thread is
	 * running the normal engine loop, so engine code has to ask rather than assume.
	 */
	virtual bool IsMovieOwningBackBuffer() const { return false; }

	/** True while the movie owns the screen and the game must not draw. False while a game lets itself draw underneath the movie (MoviePlayer.DetachedHoldExtraFrames or SetDetachedHoldDrawUnder). */
	virtual bool IsMovieBlockingViewportRedraw() const { return IsMovieOwningBackBuffer(); }

	/** True on the frame the movie hands the screen back to the game after the game drew underneath it (MoviePlayer.DetachedHoldExtraFrames), so that frame shows the game picture. */
	virtual bool IsMovieHandBackFrame() const { return false; }

	/** Return once nothing the loading thread started before the pause is still running. Commands it already queued still need the caller's flush. Game thread only. */
	virtual void WaitForRenderingSuspended() {}
};

