// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGInputOutputSettings.h"
#include "PCGNode.h"
#include "Elements/PCGDataFromActor.h"
#include "Tests/PCGComponentTestCommon.h"
#include "Tests/PCGTestsCommon.h"

#include "Algo/AnyOf.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Templates/Function.h"

#if WITH_EDITOR

/** Get Actor Data copying the retained output of PCG components, legacy and Lite in every combination. */
namespace PCGDataFromActorComponentOutputTest
{
	using namespace PCGComponentTestCommon;

	const FName UpstreamTag = TEXT("PCGTestUpstream");
	const FName ExpectedPinLabel("Expected");
	const FName UnexpectedPinLabel("Unexpected");
	const FName SinglePointPinLabel("Single Point");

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

	void AddOutputPins(UPCGGraph* Graph, TConstArrayView<FName> PinLabels)
	{
		UPCGNode* OutputNode = Graph->GetOutputNode();
		UPCGGraphInputOutputSettings* OutputSettings = CastChecked<UPCGGraphInputOutputSettings>(OutputNode->GetSettings());
		for (const FName& PinLabel : PinLabels)
		{
			const FPCGPinProperties& AddedPin = OutputSettings->AddPin(FPCGPinProperties(PinLabel));
			ensure(AddedPin.Label == PinLabel);
		}

		OutputNode->UpdateAfterSettingsChangeDuringCreation();
	}

	/** Graph producing a single point on each of the given output pins, and nothing on the default one. */
	UPCGGraph* MakePinnedPointsGraph(TConstArrayView<FName> PinLabels)
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, { FTransform::Identity });
		AddOutputPins(Graph, PinLabels);
		for (const FName& PinLabel : PinLabels)
		{
			Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PinLabel);
		}

		return Graph;
	}

	/**
	 * Graph copying the retained output of the PCG components found on the actors tagged as upstream, optionally of one component class only.
	 * Each expected pin, and the Single Point pin when enabled, is forwarded to an output pin of the same name.
	 */
	UPCGGraph* MakeComponentOutputGraph(TSubclassOf<UActorComponent> ComponentClass = nullptr, TFunction<void(UPCGDataFromActorSettings&)> ConfigureSettings = nullptr)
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

		if (ConfigureSettings)
		{
			ConfigureSettings(*Settings);
			DataFromActorNode->UpdateAfterSettingsChangeDuringCreation();
		}

		TArray<FName> ForwardedPins = Settings->ExpectedPins;
		if (Settings->bAlsoOutputSinglePointData)
		{
			ForwardedPins.Add(SinglePointPinLabel);
		}

		Graph->AddEdge(DataFromActorNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		AddOutputPins(Graph, ForwardedPins);
		for (const FName& ForwardedPin : ForwardedPins)
		{
			Graph->AddEdge(DataFromActorNode, ForwardedPin, Graph->GetOutputNode(), ForwardedPin);
		}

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

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorNewNodeRoutesUnmatchedPinTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.NewNodeRoutesUnmatchedPin", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorNewNodeRoutesUnmatchedPinTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePinnedPointsGraph({ ExpectedPinLabel, UnexpectedPinLabel }));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph(/*ComponentClass=*/nullptr, [](UPCGDataFromActorSettings& Settings)
	{
		Settings.ExpectedPins = { ExpectedPinLabel };
	}));

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));

	const FPCGDataCollection& DownstreamOutput = Downstream->GetGeneratedGraphOutput();
	const TArray<FPCGTaggedData> ExpectedPinData = DownstreamOutput.GetInputsByPin(ExpectedPinLabel);
	UTEST_EQUAL("One data on the expected pin", ExpectedPinData.Num(), 1);
	UTEST_FALSE("Expected pin data is not tagged with its pin", ExpectedPinData[0].Tags.Contains(ExpectedPinLabel.ToString()));

	const TArray<FPCGTaggedData> DefaultPinData = DownstreamOutput.GetInputsByPin(PCGPinConstants::DefaultOutputLabel);
	UTEST_EQUAL("Unmatched pin data is routed to the default pin", DefaultPinData.Num(), 1);
	UTEST_TRUE("Default pin data is tagged with its original pin", DefaultPinData[0].Tags.Contains(UnexpectedPinLabel.ToString()));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorNewNodeRoutesUnmatchedPinNextToSinglePointPinTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.NewNodeRoutesUnmatchedPinNextToSinglePointPin", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorNewNodeRoutesUnmatchedPinNextToSinglePointPinTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePinnedPointsGraph({ UnexpectedPinLabel }));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph(/*ComponentClass=*/nullptr, [](UPCGDataFromActorSettings& Settings)
	{
		Settings.bAlsoOutputSinglePointData = true;
	}));

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));

	// The extra Single Point pin means the node no longer has a lone output pin that all data collapses onto.
	const TArray<FPCGTaggedData> DefaultPinData = Downstream->GetGeneratedGraphOutput().GetInputsByPin(PCGPinConstants::DefaultOutputLabel);
	UTEST_EQUAL("Unmatched pin data is routed to the default pin", DefaultPinData.Num(), 1);
	UTEST_TRUE("Default pin data is tagged with its original pin", DefaultPinData[0].Tags.Contains(UnexpectedPinLabel.ToString()));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorSinglePointPinMatchesComponentPinTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.SinglePointPinMatchesComponentPin", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorSinglePointPinMatchesComponentPinTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePinnedPointsGraph({ SinglePointPinLabel }));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph(/*ComponentClass=*/nullptr, [](UPCGDataFromActorSettings& Settings)
	{
		Settings.bAlsoOutputSinglePointData = true;
	}));

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));

	const FPCGDataCollection& DownstreamOutput = Downstream->GetGeneratedGraphOutput();
	UTEST_EQUAL("Nothing is routed to the default pin", DownstreamOutput.GetInputsByPin(PCGPinConstants::DefaultOutputLabel).Num(), 0);

	// Only the component data carries the grid size tag, the actor single points don't.
	const FString UnboundedGridTag = TEXT("PCG_GridSize_") + FString::FromInt(PCGHiGenGrid::GridToGridSize(EPCGHiGenGrid::Unbounded));
	const TArray<FPCGTaggedData> SinglePointPinData = DownstreamOutput.GetInputsByPin(SinglePointPinLabel);
	UTEST_TRUE("Component data reaches the Single Point pin", Algo::AnyOf(SinglePointPinData, [&UnboundedGridTag](const FPCGTaggedData& TaggedData) { return TaggedData.Tags.Contains(UnboundedGridTag); }));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorRoutedUnmatchedPinWarnsTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.RoutedUnmatchedPinWarns", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorRoutedUnmatchedPinWarnsTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	AddExpectedMessage(TEXT("It was routed to the default output pin"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences=*/0, /*IsRegex=*/false);

	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePinnedPointsGraph({ ExpectedPinLabel, UnexpectedPinLabel }));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph(/*ComponentClass=*/nullptr, [](UPCGDataFromActorSettings& Settings)
	{
		Settings.ExpectedPins = { ExpectedPinLabel };
		Settings.bWarnOnUnmatchedPins = true;
	}));

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));
	UTEST_EQUAL("Unmatched pin data is routed to the default pin", Downstream->GetGeneratedGraphOutput().GetInputsByPin(PCGPinConstants::DefaultOutputLabel).Num(), 1);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorExistingNodeDiscardsUnmatchedPinTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.ExistingNodeDiscardsUnmatchedPin", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorExistingNodeDiscardsUnmatchedPinTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	AddExpectedMessage(TEXT("It was discarded"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences=*/0, /*IsRegex=*/false);

	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePinnedPointsGraph({ ExpectedPinLabel, UnexpectedPinLabel }));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph(/*ComponentClass=*/nullptr, [](UPCGDataFromActorSettings& Settings)
	{
		// Values existing nodes load with.
		Settings.bRouteUnmatchedPinsToDefaultPin = false;
		Settings.bWarnOnUnmatchedPins = true;
		Settings.ExpectedPins = { ExpectedPinLabel };
	}));

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));

	const FPCGDataCollection& DownstreamOutput = Downstream->GetGeneratedGraphOutput();
	UTEST_EQUAL("One data on the expected pin", DownstreamOutput.GetInputsByPin(ExpectedPinLabel).Num(), 1);
	UTEST_EQUAL("Unmatched pin data is discarded", DownstreamOutput.GetInputsByPin(PCGPinConstants::DefaultOutputLabel).Num(), 0);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDataFromActorExistingNodeKeepsUnmatchedPinOnLoneDefaultPinTest, FPCGDataFromActorComponentOutputTest, "Plugins.PCG.DataFromActor.ComponentOutput.ExistingNodeKeepsUnmatchedPinOnLoneDefaultPin", PCGTestsCommon::TestFlags)

bool FPCGDataFromActorExistingNodeKeepsUnmatchedPinOnLoneDefaultPinTest::RunTest(const FString& Parameters)
{
	using namespace PCGDataFromActorComponentOutputTest;
	FWorldHarness Harness;
	UPCGComponentLite* Upstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/true, MakePinnedPointsGraph({ UnexpectedPinLabel }));
	UPCGComponentLite* Downstream = AddComponent<UPCGComponentLite>(Harness, /*bUpstream=*/false, MakeComponentOutputGraph(/*ComponentClass=*/nullptr, [](UPCGDataFromActorSettings& Settings)
	{
		// Values existing nodes load with.
		Settings.bRouteUnmatchedPinsToDefaultPin = false;
		Settings.bWarnOnUnmatchedPins = true;
	}));

	UTEST_TRUE("Generated in order", GenerateInOrder(Harness, Upstream, Downstream));

	// A node without expected pins collects every component output pin on its only output pin, as it always did.
	const TArray<FPCGTaggedData> DefaultPinData = Downstream->GetGeneratedGraphOutput().GetInputsByPin(PCGPinConstants::DefaultOutputLabel);
	UTEST_EQUAL("Unmatched pin data is on the default pin", DefaultPinData.Num(), 1);
	UTEST_FALSE("Default pin data is not tagged with its original pin", DefaultPinData[0].Tags.Contains(UnexpectedPinLabel.ToString()));

	return true;
}

#endif // WITH_EDITOR
