// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadencePredictsTickEventsComponent.h"

#include "Cadence/CadenceSubsystem.h"
#include "CadencePredictsTickSubsystem.h"
#include "CadenceSceneGraph.gen.h"
#include "Engine/World.h"
#include "EntityReplicationUtil.h"
#include "HAL/IConsoleManager.h"
#include "IVersePredictsModule.h"
#include "UObject/Package.h"
#include "VerseString.h"
#include "VerseValue.h"

#include "Cadence.predicts_tick_events_component.gen.ipp"
#include "CadenceSceneGraph.gen.ipp"

DEFINE_LOG_CATEGORY_STATIC(LogCadencePredictsTick, Log, All);

namespace UE::CadenceSceneGraph::Private
{
	static TAutoConsoleVariable<bool> CVarLogPredicts(
		TEXT("cadence.SceneGraph.LogPredicts"),
		false,
		TEXT("Print the messages Verse passes to LogPredicts."));

	static const TCHAR* GetNetModeName(const UWorld* World)
	{
		switch (World ? World->GetNetMode() : NM_MAX)
		{
		case NM_Standalone: return TEXT("Standalone");
		case NM_DedicatedServer: return TEXT("DedicatedServer");
		case NM_ListenServer: return TEXT("ListenServer");
		case NM_Client: return TEXT("Client");
		default: return TEXT("NoWorld");
		}
	}
}

namespace verse
{
	PREDICTS_TICK_EVENTS_COMPONENT_IMPL()

	void predicts_tick_events_component::SignalTickPredicts(double DeltaSeconds)
	{
		subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(TickEvent.Get().GetObject().Get());
		if (Event != nullptr)
		{
			Event->Signal(FVerseValue(DeltaSeconds));
		}
	}

	void predicts_tick_events_component::OnBeginSimulationInternal()
	{
		component::OnBeginSimulationInternal();

		/** The event is the subscriptions' context, and this makes the component a root once it has a <predicts> subscriber, so clients get it and its event field. */
		if (UE::Net::EntityReplicationUtil::IsServerWorld(GetEntity()))
		{
			VersePredicts().ServerAddEventTriggers(this, { TickEvent.Get().GetObject() });
		}

		if (UWorld* World = GetWorld())
		{
			if (UCadencePredictsTickSubsystem* TickSubsystem = World->GetSubsystem<UCadencePredictsTickSubsystem>())
			{
				TickSubsystem->AddComponent(*this);
			}
		}
	}

	void predicts_tick_events_component::OnEndSimulationInternal()
	{
		if (UWorld* World = GetWorld())
		{
			if (UCadencePredictsTickSubsystem* TickSubsystem = World->GetSubsystem<UCadencePredictsTickSubsystem>())
			{
				TickSubsystem->RemoveComponent(*this);
			}
		}

		component::OnEndSimulationInternal();
	}

	void Cadence::LogPredicts(TNonNullPtr<verse::component> Source, verse::string const& Message)
	{
		using namespace UE::CadenceSceneGraph::Private;

		if (!CVarLogPredicts.GetValueOnGameThread())
		{
			return;
		}

		/** The PIE instance tells single-process PIE worlds apart: they all carry the map's name. */
		const UWorld* World = Source->GetWorld();
		UE_LOGF(LogCadencePredictsTick, Log, "[%ls PIE%d %ls] Frame=%llu ServerFrame=%llu Resim=%d: %ls",
			World ? *World->GetName() : TEXT("None"),
			World ? World->GetOutermost()->GetPIEInstanceID() : INDEX_NONE,
			GetNetModeName(World),
			UCadenceSubsystem::GetCadenceFrameNumber(World),
			UCadenceSubsystem::GetCadenceServerFrameNumber(World),
			UCadenceSubsystem::IsResimulatingFrame(World) ? 1 : 0,
			*VerseStringToFString(Message));
	}
}
