// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosVisualDebugger/ChaosVDParticleExtraData.h"
#include "ChaosVisualDebugger/ChaosVDTraceMacros.h"
#include "ChaosVisualDebugger/ChaosVisualDebuggerTrace.h"
#include "DataWrappers/ChaosVDProbeValues.h"
#include "Trace/DataProcessors/ChaosVDParticleExtraDataProcessor.h"

namespace UE::ChaosVDToolset::Tests::ExtraDataTrace
{
	using namespace Chaos::VisualDebugger;

	FChaosVDExtraDataStructEntry Entry(const TCHAR* TypePath)
	{
		FChaosVDExtraDataStructEntry NewEntry;
		NewEntry.StructTypePath = FName(TypePath);
		return NewEntry;
	}

	FChaosVDExtraDataCategory Category(const TCHAR* Name, TArray<FChaosVDExtraDataStructEntry> Entries)
	{
		FChaosVDExtraDataCategory NewCategory;
		NewCategory.CategoryName = FName(Name);
		NewCategory.Entries = MoveTemp(Entries);
		return NewCategory;
	}

	TArray<FName> TypePaths(const FChaosVDExtraDataCategory& InCategory)
	{
		TArray<FName> Paths;
		for (const FChaosVDExtraDataStructEntry& CategoryEntry : InCategory.Entries)
		{
			Paths.Add(CategoryEntry.StructTypePath);
		}
		return Paths;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDExtraDataMacrosTest, "ChaosVDToolset.Engine.ExtraDataMacros",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChaosVDExtraDataMacrosTest::RunTest(const FString& Parameters)
{
	// This test checks that the documented argument forms compile: a string literal and an FName expression. Running
	// them while a CVD recording is active would write test data into it.
	if (FChaosVisualDebuggerTrace::IsTracing())
	{
		AddInfo(TEXT("Skipped: a CVD recording is active."));
		return true;
	}

	FChaosVDProbeValues Probe;
	Probe.Add(TEXT("Speed"), 1.0);

	CVD_TRACE_PARTICLE_EXTRA_DATA(1, 2, "MacroTest", FChaosVDProbeValues, Probe);
	CVD_TRACE_PARTICLE_EXTRA_DATA(1, 2, FName(TEXT("MacroTest")), FChaosVDProbeValues, Probe);
	CVD_TRACE_PARTICLE_EXTRA_DATA_IN_CHANNEL(1, 2, FName(TEXT("Default")), FName(TEXT("MacroTest")), FChaosVDProbeValues, Probe);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDExtraDataMergeTest, "ChaosVDToolset.Engine.ExtraDataMerge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChaosVDExtraDataMergeTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset::Tests::ExtraDataTrace;

	FChaosVDParticleExtraData Stored;
	Stored.SolverID = 1;
	Stored.ParticleID = 2;
	Stored.Categories.Add(Category(TEXT("Sync State"), { Entry(TEXT("/Script/Mover.MoverSyncState")) }));

	FChaosVDParticleExtraData Incoming;
	Incoming.SolverID = 1;
	Incoming.ParticleID = 2;
	Incoming.Categories.Add(Category(TEXT("Sync State"), { Entry(TEXT("/Script/Mover.MoverDefaultSyncState")) }));
	Incoming.Categories.Add(Category(TEXT("DemoProbe"), { Entry(TEXT("/Script/ChaosVDRuntime.ChaosVDProbeValues")) }));

	FChaosVDParticleExtraDataProcessor::MergeExtraData(Stored, MoveTemp(Incoming));

	if (!TestEqual(TEXT("same-named categories merge, new ones are added"), Stored.Categories.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("first category keeps its name"), Stored.Categories[0].CategoryName, FName(TEXT("Sync State")));
	TestEqual(TEXT("entries of the same category are appended in trace order"), TypePaths(Stored.Categories[0]),
		TArray<FName>({ FName(TEXT("/Script/Mover.MoverSyncState")), FName(TEXT("/Script/Mover.MoverDefaultSyncState")) }));
	TestEqual(TEXT("new category is added after the existing ones"), Stored.Categories[1].CategoryName, FName(TEXT("DemoProbe")));
	TestEqual(TEXT("new category keeps its entries"), Stored.Categories[1].Entries.Num(), 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
