// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "Elements/PCGDataFromActor.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR

/** Get Actor Data copying the retained output of PCG components, legacy and Lite in every combination. */
namespace PCGDataFromActorComponentOutputTest
{
	using namespace PCGComponentTestCommon;

	const FName UpstreamTag = TEXT("PCGTestUpstream");

	/** Actor the downstream graphs select, or a plain one. Every actor overlaps the others at the origin. */
	AActor* SpawnActor(FWorldHarness& Harness, bool bUpstream)
	{
		return bUpstream ? Harness.SpawnActor({ UpstreamTag }) : Harness.SpawnActor();
	}

	/** Registered component with its graph assigned, on a fresh actor. */
	template <typename ComponentType>
	ComponentType* AddComponent(FWorldHarness& Harness, bool bUpstream, UPCGGraph* Graph)
	{
		ComponentType* Component = Harness.AddComponent<ComponentType>(SpawnActor(Harness, bUpstream));
		Harness.AssignGraph(Component, Graph);
		return Component;
	}

	/** Graph copying the retained output of the PCG components found on the actors tagged as upstream, optionally of one component class only. */
	UPCGGraph* MakeComponentOutputGraph(TSubclassOf<UActorComponent> ComponentClass = nullptr)
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		UPCGDataFromActorSettings* Settings = nullptr;
		UPCGNode* DataFromActorNode = Graph->AddNodeOfType<UPCGDataFromActorSettings>(Settings);
		Settings->Mode = EPCGGetDataFromActorMode::GetDataFromPCGComponent;
		Settings->ActorSelector.ActorFilter = EPCGActorFilter::AllWorldActors;
		Settings->ActorSelector.ActorSelection = EPCGActorSelection::ByTag;
		Settings->ActorSelector.ActorSelectionTag = UpstreamTag;
		Settings->ActorSelector.bSelectMultiple = true;
		if (ComponentClass)
		{
			Settings->ComponentSelector.ComponentSelection = EPCGComponentSelection::ByClass;
			Settings->ComponentSelector.ComponentSelectionClass = ComponentClass;
		}

		Graph->AddEdge(DataFromActorNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		return Graph;
	}
}

class FPCGDataFromActorComponentOutputTest : public PCGComponentTestCommon::FComponentAutomationTest
{
public:
	using FComponentAutomationTest::FComponentAutomationTest;

protected:
	/** Generates the upstream to completion, then the downstream. */
	bool GenerateInOrder(PCGComponentTestCommon::FWorldHarness& Harness, UPCGComponentBase* Upstream, UPCGComponentBase* Downstream)
	{
		bool bResult = TestTrue(TEXT("Upstream generation accepted"), PCGComponentTestCommon::Generate(Upstream) != InvalidPCGTaskId);
		bResult &= TestTrue(TEXT("Upstream generated"), Harness.TickUntilIdle());
		bResult &= TestTrue(TEXT("Downstream generation accepted"), PCGComponentTestCommon::Generate(Downstream) != InvalidPCGTaskId);
		bResult &= TestTrue(TEXT("Downstream generated"), Harness.TickUntilIdle());
		return bResult;
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorLiteReadsLiteTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.LiteReadsLite", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorLiteReadsLiteTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePointsGraph(3));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph());

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));
	UTEST_EQUAL("Upstream points", CountOutputPoints(Upstream), 3);
	UTEST_EQUAL("Downstream copies the upstream points", CountOutputPoints(Downstream), 3);

	// The copy is owned by the downstream component, and tagged with the grid the upstream executed on: unbounded, like any non-partitioned component.
	const FPCGDataCollection& UpstreamOutput = Upstream->GetGeneratedGraphOutput();
	const FPCGDataCollection& DownstreamOutput = Downstream->GetGeneratedGraphOutput();
	const FString UnboundedGridTag = TEXT("PCG_GridSize_") + FString::FromInt(PCGHiGenGrid::GridToGridSize(EPCGHiGenGrid::Unbounded));
	UTEST_EQUAL("One downstream data", DownstreamOutput.TaggedData.Num(), 1);
	UTEST_EQUAL("One upstream data", UpstreamOutput.TaggedData.Num(), 1);
	UTEST_TRUE("Downstream data is not the upstream data", DownstreamOutput.TaggedData[0].Data != UpstreamOutput.TaggedData[0].Data);
	UTEST_TRUE("Downstream data is owned by the downstream component", DownstreamOutput.TaggedData[0].Data->GetOuter() == Downstream);
	UTEST_TRUE("Downstream data is tagged with the unbounded grid", DownstreamOutput.TaggedData[0].Tags.Contains(UnboundedGridTag));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorLegacyReadsLiteTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.LegacyReadsLite", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorLegacyReadsLiteTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePointsGraph(3));
	UPCGComponent* Downstream = AddComponent<UPCGComponent>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph());

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));
	UTEST_EQUAL("Downstream copies the upstream points", CountOutputPoints(Downstream), 3);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorLiteReadsLegacyTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.LiteReadsLegacy", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorLiteReadsLegacyTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponent* Upstream = AddComponent<UPCGComponent>(Harness, /*bUpstream=*/true, MakePointsGraph(3));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph());

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));
	UTEST_EQUAL("Downstream copies the upstream points", CountOutputPoints(Downstream), 3);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorWaitsForGeneratingUpstreamTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.WaitsForGeneratingUpstream", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorWaitsForGeneratingUpstreamTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePointsGraph(4));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph());

	// Both are scheduled before anything runs: the downstream has to wait on the upstream task rather than read an empty output.
	UTEST_TRUE("Upstream generation accepted", Generate(Upstream) != InvalidPCGTaskId);
	UTEST_TRUE("Upstream generating", Upstream->IsGenerating());
	UTEST_TRUE("Downstream generation accepted", Generate(Downstream) != InvalidPCGTaskId);
	UTEST_TRUE("Both generated", Harness.TickUntilIdle());
	UTEST_EQUAL("Downstream waited for the upstream output", CountOutputPoints(Downstream), 4);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorUngeneratedUpstreamStaysAbsentTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.UngeneratedUpstreamStaysAbsent", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorUngeneratedUpstreamStaysAbsentTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponentLite* LiteUpstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePointsGraph(3));
	UPCGComponent* LegacyUpstream = AddComponent<UPCGComponent>(Harness, /*bUpstream=*/true, MakePointsGraph(3));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph());

	// Content that was never generated is deliberately absent: reading it does not produce it.
	UTEST_TRUE("Downstream generation accepted", Generate(Downstream) != InvalidPCGTaskId);
	UTEST_TRUE("Downstream generated", Harness.TickUntilIdle());
	UTEST_EQUAL("Nothing copied", CountOutputPoints(Downstream), 0);
	UTEST_FALSE("Lite upstream left ungenerated", LiteUpstream->GetExecutionState().IsGenerated());
	UTEST_FALSE("Legacy upstream left ungenerated", LegacyUpstream->GetExecutionState().IsGenerated());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorUngeneratedPreviewUpstreamGeneratesTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.UngeneratedPreviewUpstreamGenerates", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorUngeneratedPreviewUpstreamGeneratesTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponent* Upstream = AddComponent<UPCGComponent>(Harness, /*bUpstream=*/true, MakePointsGraph(3));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph());

	// Preview content of the legacy component is never saved, so the reader generates it first.
	Upstream->SetEditingMode(EPCGEditorDirtyMode::Preview, EPCGEditorDirtyMode::Preview);
	UTEST_TRUE("Downstream generation accepted", Generate(Downstream) != InvalidPCGTaskId);
	UTEST_TRUE("Both generated", Harness.TickUntilIdle());
	UTEST_TRUE("Upstream generated by the reader", Upstream->GetExecutionState().IsGenerated());
	UTEST_EQUAL("Downstream copies the upstream points", CountOutputPoints(Downstream), 3);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorComponentSelectorDistinguishesSourcesTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.ComponentSelectorDistinguishesSources", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorComponentSelectorDistinguishesSourcesTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	AActor* UpstreamActor = SpawnActor(Harness, /*bUpstream=*/true);
	UPCGComponentLite* LiteUpstream = Harness.AddComponent<UPCGComponentLite>(UpstreamActor);
	Harness.AssignGraph(LiteUpstream, MakePointsGraph(2));
	UPCGComponent* LegacyUpstream = Harness.AddComponent<UPCGComponent>(UpstreamActor);
	Harness.AssignGraph(LegacyUpstream, MakePointsGraph(3));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph(UPCGComponentLite::StaticClass()));

	UTEST_TRUE("Lite upstream generation accepted", Generate(LiteUpstream) != InvalidPCGTaskId);
	UTEST_TRUE("Legacy upstream generation accepted", Generate(LegacyUpstream) != InvalidPCGTaskId);
	UTEST_TRUE("Upstreams generated", Harness.TickUntilIdle());

	UTEST_TRUE("Downstream generation accepted", Generate(Downstream) != InvalidPCGTaskId);
	UTEST_TRUE("Downstream generated", Harness.TickUntilIdle());
	UTEST_EQUAL("Lite output only", CountOutputPoints(Downstream), 2);

	// Swapping the graph regenerates the downstream with the new selector.
	Harness.AssignGraph(Downstream, MakeComponentOutputGraph(UPCGComponent::StaticClass()));
	UTEST_EQUAL("Legacy output only", CountOutputPoints(Downstream), 3);

	Harness.AssignGraph(Downstream, MakeComponentOutputGraph());
	UTEST_EQUAL("Both outputs", CountOutputPoints(Downstream), 5);
	UTEST_EQUAL("One data per source", Downstream->GetGeneratedGraphOutput().TaggedData.Num(), 2);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorUpstreamChangeRefreshesDownstreamTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.UpstreamChangeRefreshesDownstream", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorUpstreamChangeRefreshesDownstreamTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePointsGraph(3));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph());

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));
	UTEST_EQUAL("Downstream copies the upstream points", CountOutputPoints(Downstream), 3);

	// The downstream tracks the upstream actor's PCG output: a regenerated upstream refreshes it.
	Harness.AssignGraph(Upstream, MakePointsGraph(5));
	UTEST_EQUAL("Upstream points", CountOutputPoints(Upstream), 5);
	UTEST_EQUAL("Downstream follows the upstream", CountOutputPoints(Downstream), 5);

	return true;
}

#endif // WITH_EDITOR
