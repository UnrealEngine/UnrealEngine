// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TickEvents.h"
#include "Engine/World.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "VerseExecution.h"
#include "SceneGraph.tick_events.gen.ipp"

namespace verse {

TICK_EVENTS_IMPL();

void tick_events::Init(TNotNull<const UWorldExecutionSubsystem*> ForWorld) const
{
	const UWorld* World = ForWorld->GetWorld();
	PrePhysics->SetTickEventsPhase(ForWorld->PrePhysics.ExecutionPhase, World, TG_PrePhysics);
	StartPhysics->SetTickEventsPhase(ForWorld->StartPhysics.ExecutionPhase, World, TG_StartPhysics);
	DuringPhysics->SetTickEventsPhase(ForWorld->DuringPhysics.ExecutionPhase, World, TG_DuringPhysics);
	EndPhysics->SetTickEventsPhase(ForWorld->EndPhysics.ExecutionPhase, World, TG_EndPhysics);
	PostPhysics->SetTickEventsPhase(ForWorld->PostPhysics.ExecutionPhase, World, TG_PostPhysics);
	// Deliberately unbound from the world's EndFrame window, as before: its handlers run from the global execution manager
	EndFrame->SetTickEventsPhase(nullptr, World, TG_EndFrame);
}

tick_events* tick_events::FindForWorld(const UWorld* World)
{
	// The member, not GetTickEvents: this must answer null before Initialize and after Deinitialize
	const UWorldExecutionSubsystem* Execution = World ? World->GetSubsystem<UWorldExecutionSubsystem>() : nullptr;
	return Execution ? Execution->TickEvents.Get() : nullptr;
}

execution_listenable* tick_events::GetPhaseListenable(ETickingGroup Group) const
{
	switch (Group)
	{
	case TG_PrePhysics: return PrePhysics.Get().Get();
	case TG_StartPhysics: return StartPhysics.Get().Get();
	case TG_DuringPhysics: return DuringPhysics.Get().Get();
	case TG_EndPhysics: return EndPhysics.Get().Get();
	case TG_PostPhysics: return PostPhysics.Get().Get();
	case TG_EndFrame: return EndFrame.Get().Get();
	default: return nullptr;
	}
}

void tick_events::DeInit()
{
	PrePhysics->ClearSubscriptions();
	StartPhysics->ClearSubscriptions();
	DuringPhysics->ClearSubscriptions();
	EndPhysics->ClearSubscriptions();
	PostPhysics->ClearSubscriptions();
	EndFrame->ClearSubscriptions();
}
}
