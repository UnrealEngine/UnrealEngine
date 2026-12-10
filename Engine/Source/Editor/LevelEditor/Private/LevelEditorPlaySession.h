// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

class UAsyncFunctionResultVoid;

/** Play session control behind ULevelEditorSubsystem's SetPlaySessionPaused, IsPlaySessionPaused and StepPlaySessionFrames. */
namespace UE::LevelEditor::Private
{
	/**
	 * Why scripts can't read the play session's pause state now, or an empty string if they can. A session is still starting
	 * while an online login delays the creation of its worlds; a pause then would miss the worlds created after it.
	 */
	FString GetPlaySessionStateError();

	/** Why scripts can't pause, resume or step the play session now, or an empty string if they can. */
	FString GetPlaySessionControlError();

	bool AreAllPlaySessionWorldsPaused();

	bool IsAnyPlaySessionWorldPaused();

	/** Whether a world of the play session ticks each frame, which a frame step needs. */
	bool HasTickingPlaySessionWorld();

	/** Whether a StepPlaySessionFrames call is running. */
	bool IsPlaySessionFrameStepRunning();

	/**
	 * Steps the first frame of a new step, which completes Result. The caller checks that no step is running and that the session
	 * is paused and has a ticking world.
	 */
	void StartPlaySessionFrameStep(UAsyncFunctionResultVoid& Result, int32 NumFrames);

	/** Stops the running step, if any, and completes its result with Error. Leaves the worlds as they are. */
	void FinishPlaySessionFrameStep(const FString& Error);
}
