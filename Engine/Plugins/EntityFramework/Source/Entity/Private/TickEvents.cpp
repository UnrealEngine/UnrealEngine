// Copyright Epic Games, Inc. All Rights Reserved.

#include "TickEvents.h"
#include "ExecutionEngine.h"
#include "VerseExecution.h"
#include "SceneGraph.tick_events.gen.ipp"

namespace verse {

TICK_EVENTS_IMPL();

void tick_events::Init(TNotNull<const UWorldExecutionSubsystem*> ForWorld) const
{
	PrePhysics->SetPhase(ForWorld->PrePhysics.ExecutionPhase);
	StartPhysics->SetPhase(ForWorld->StartPhysics.ExecutionPhase);
	DuringPhysics->SetPhase(ForWorld->DuringPhysics.ExecutionPhase);
	EndPhysics->SetPhase(ForWorld->EndPhysics.ExecutionPhase);
	PostPhysics->SetPhase(ForWorld->PostPhysics.ExecutionPhase);
}

void tick_events::DeInit()
{
	PrePhysics->ClearSubscriptions();
	StartPhysics->ClearSubscriptions();
	DuringPhysics->ClearSubscriptions();
	EndPhysics->ClearSubscriptions();
	PostPhysics->ClearSubscriptions();
}
}
