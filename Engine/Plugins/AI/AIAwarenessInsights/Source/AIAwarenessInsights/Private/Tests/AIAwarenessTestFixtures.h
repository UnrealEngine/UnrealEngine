// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Model/AIAwarenessTimeline.h"

/** Helpers shared by the AIAwarenessInsights automation tests. */
namespace UE::AIAwarenessInsights::Tests
{
	/** The viewer runs in the editor and in the standalone Unreal Insights program. */
	inline constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

	// Example sense codes, as a game would describe them in its StimType and StimCategory name tables.
	inline constexpr uint8 SenseSeeing = 0;
	inline constexpr uint8 SenseSeen = 1;
	inline constexpr uint8 SenseDamage = 3;
	inline constexpr uint8 SenseHeard = 4;

	inline void AddAgent(FAIAwarenessTimeline& Timeline, uint64 AgentId, const TCHAR* Name, const TCHAR* Kind, const TCHAR* Model = TEXT(""))
	{
		FAIAwarenessAgentInfo Agent;
		Agent.AgentId = AgentId;
		Agent.Name = Name;
		Agent.Kind = Kind;
		Agent.Model = Model;
		Timeline.AddAgent(Agent);
	}

	/** Timeline with the stimulus category table a game sends at the start of a trace. */
	inline FAIAwarenessTimeline MakeCategorizedTimeline()
	{
		FAIAwarenessTimeline Timeline;
		Timeline.AddNameTableEntry(NameDomains::StimulusCategory, SenseSeeing, TEXT("Sight"), 0);
		Timeline.AddNameTableEntry(NameDomains::StimulusCategory, SenseSeen, TEXT("Sight"), 0);
		Timeline.AddNameTableEntry(NameDomains::StimulusCategory, SenseDamage, TEXT("Damage"), 0);
		Timeline.AddNameTableEntry(NameDomains::StimulusCategory, SenseHeard, NameDomains::HearingCategory, 0);
		return Timeline;
	}

	/** A noise with one listener (none when ListenerId is 0), who heard it when HeardCount > 0. */
	inline FAIAwarenessNoiseRecord MakeNoise(uint32 NoiseId, double Time, uint64 InstigatorId, const FVector& Location, uint64 ListenerId, const FString& Tag = TEXT("Footstep"), uint16 HeardCount = 1)
	{
		FAIAwarenessNoiseRecord Noise;
		Noise.NoiseId = NoiseId;
		Noise.Time = Time;
		Noise.InstigatorId = InstigatorId;
		Noise.Location = Location;
		Noise.HeardCount = HeardCount;
		Noise.Tag = Tag;
		if (ListenerId != 0)
		{
			FAIAwarenessNoiseListenerRecord Listener;
			Listener.ListenerId = ListenerId;
			Listener.Result = HeardCount > 0 ? FAIAwarenessTimeline::NoiseListenerResultHeard : 1;
			Noise.Listeners.Add(Listener);
		}
		return Noise;
	}

	inline FAIAwarenessPerceivedRecord MakePerceived(double Time, uint64 ObserverId, uint64 SourceId, const FVector& StimLocation, bool bIsGoal = true, uint8 Sense = SenseHeard)
	{
		FAIAwarenessPerceivedRecord Perceived;
		Perceived.Time = Time;
		Perceived.ObserverId = ObserverId;
		Perceived.SourceId = SourceId;
		Perceived.StimLocation = StimLocation;
		Perceived.Strength = 1.f;
		Perceived.bIsGoal = bIsGoal;
		Perceived.Sense = Sense;
		// A hearing stimulus carries its noise's tag; matches MakeNoise's default.
		Perceived.Tag = Sense == SenseHeard ? TEXT("Footstep") : TEXT("");
		return Perceived;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
