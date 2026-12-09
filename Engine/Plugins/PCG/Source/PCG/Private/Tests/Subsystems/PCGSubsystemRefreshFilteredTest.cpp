// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGSubsystem.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "Misc/AutomationTest.h"

#if WITH_EDITOR

/** The subsystem's filtered refresh reaches every registered actor component, whatever its component class. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGSubsystemRefreshAllComponentsFilteredTest, PCGComponentTestCommon::FComponentAutomationTest, "Plugins.PCG.Subsystem.RefreshAllComponentsFiltered", PCGTestsCommon::TestFlags)

bool FPCGSubsystemRefreshAllComponentsFilteredTest::RunTest(const FString& Parameters)
{
	using namespace PCGComponentTestCommon;
	FWorldHarness Harness;
	UPCGComponentLite* Lite = Harness.AddComponent<UPCGComponentLite>(Harness.SpawnActor());
	Harness.AssignGraph(Lite, MakePointsGraph(2));
	UPCGComponent* Legacy = Harness.AddComponent<UPCGComponent>(Harness.SpawnActor());
	Harness.AssignGraph(Legacy, MakePointsGraph(3));

	UTEST_TRUE("Lite generation accepted", Generate(Lite) != InvalidPCGTaskId);
	UTEST_TRUE("Legacy generation accepted", Generate(Legacy) != InvalidPCGTaskId);
	UTEST_TRUE("Both generated", Harness.TickUntilIdle());
	UTEST_TRUE("Both completed", TestGenerationStatuses(TEXT("Initial generations"), Harness.GenerationStatuses, { EPCGGenerationStatus::Completed, EPCGGenerationStatus::Completed }));
	const int32 NumGenerations = Harness.GenerationStatuses.Num();

	// A refresh regenerates stale content only, so the components are dirtied first; the filter then decides who is refreshed.
	Lite->DirtyGenerated();
	Legacy->DirtyGenerated();
	Harness.Subsystem->RefreshAllComponentsFiltered([Lite](UPCGComponentBase* InComponent) { return InComponent == Lite; });
	UTEST_TRUE("Lite refresh scheduled", Lite->IsRefreshInProgress());
	UTEST_FALSE("Legacy left alone", Legacy->IsRefreshInProgress());
	UTEST_TRUE("Lite refreshed", Harness.TickUntilIdle());
	UTEST_EQUAL("Lite regenerated once", Harness.GenerationStatuses.Num(), NumGenerations + 1);
	UTEST_EQUAL("Lite output kept", CountOutputPoints(Lite), 2);

	Harness.Subsystem->RefreshAllComponentsFiltered([](UPCGComponentBase*) { return true; });
	UTEST_TRUE("Lite refresh scheduled again", Lite->IsRefreshInProgress());
	UTEST_TRUE("Legacy refresh scheduled", Legacy->IsRefreshInProgress());
	UTEST_TRUE("Both refreshed", Harness.TickUntilIdle());
	// The Lite was regenerated clean by the first refresh, so only the still-dirty legacy component regenerates.
	UTEST_EQUAL("Legacy regenerated once", Harness.GenerationStatuses.Num(), NumGenerations + 2);
	UTEST_EQUAL("Legacy output kept", CountOutputPoints(Legacy), 3);

	return true;
}

#endif // WITH_EDITOR
