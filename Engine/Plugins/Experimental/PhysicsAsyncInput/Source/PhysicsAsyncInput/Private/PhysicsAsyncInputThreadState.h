// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/CriticalSection.h"
#include "UObject/ObjectPtr.h"

#include <atomic>

class UPhysicsPlayerInputListenerSubsystem;

/**
 * Physics-thread-facing state shared between UPhysicsPlayerInputListenerSubsystem (game thread)
 * and FPhysicsAsyncInputSimCallback (physics thread).
 */
struct FPhysicsAsyncInputThreadState
{
	/**
	 * Serializes physics-thread input evaluation against game-thread mutation of the Enhanced
	 * Input state it walks: mapping-context re-mirrors, injection registration, consumer routing,
	 * component-stack snapshots, and teardown. Binding mutation on pushed components is NOT
	 * covered - callers must bind before pushing (see the subsystem's usage contract).
	 */
	FCriticalSection EvaluationLock;

	/** True while the physics route is live and OwnerSubsystem may be entered from the sim step. */
	std::atomic<bool> bPhysicsEvaluationActive { false };

	/** World pause state mirrored from the game thread each frame for ProcessInputStack. */
	std::atomic<bool> bGamePaused { false };

	TObjectPtr<UPhysicsPlayerInputListenerSubsystem> OwnerSubsystem = nullptr;

	/** 
	* Sim-step entry point: drains the input consumers and runs Enhanced Input evaluation. 
	*/
	void EvaluateOnPhysicsThread(float DeltaSeconds);
};
