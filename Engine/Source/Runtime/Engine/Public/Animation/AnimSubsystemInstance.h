// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimSubsystemInstance.generated.h"

struct FAnimSubsystemUpdateContext;

/** Base structure for all anim subsystem instance data */
USTRUCT()
struct FAnimSubsystemInstance
{
	GENERATED_BODY()

	virtual ~FAnimSubsystemInstance() = default;

	// Override point used to initialize per-instance data. Called on a worker thread.
	virtual void Initialize_WorkerThread() {}

	/**
	 * Override point to process game-thread data per-frame. Called before event-graph-related work and
	 * before any worker-thread update or evaluation of this instance, so data written from the game thread
	 * can be handed to the graph here without contending with a worker.
	 */
	virtual void OnPreUpdate_GameThread(FAnimSubsystemUpdateContext& InContext) {}
};
