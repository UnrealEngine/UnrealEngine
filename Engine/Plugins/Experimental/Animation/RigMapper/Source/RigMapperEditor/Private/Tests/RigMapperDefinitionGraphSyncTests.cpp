// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "RigMapperDefinition.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraphNode.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * Covers URigMapperDefinitionEditorGraph::SyncGraphFromDefinition, which runs when the asset editor
 * opens (or a delegate fires) and the definition was changed outside the graph (bake, JSON import)
 * since the graph was last built or applied.
 *
 * The properties that matter:
 *  - a definition entry that was removed loses its node,
 *  - an entry that was added gains a node, wired to its feature,
 *  - changed features come back with their new parameters and connections,
 *  - the sync is a full rebuild of the graph (the definition is the ground truth),
 *  - and a call with no content change is a true no-op (content-hash gated, no pin churn).
 */

namespace UE::RigMapper::EditorGraph::Tests::GraphSync
{
	static URigMapperDefinition* MakeSyncDefinition()
	{
		URigMapperDefinition* Definition = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
		Definition->Inputs.Add(TEXT("SourceA"));
		Definition->Inputs.Add(TEXT("SourceB"));

		FRigMapperWsFeature Blend(TEXT("Blend"));
		Blend.Inputs.Add(TEXT("SourceA"), 0.5);
		Blend.Inputs.Add(TEXT("SourceB"), 0.25);
		Definition->Features.WeightedSums.Add(Blend);

		Definition->Outputs.Add(TEXT("TargetBlend"), TEXT("Blend"));

		return Definition;
	}

	static TArray<FString> GetLinkedInputNodeNames(const URigMapperDefinitionEditorGraphNode* InNode)
	{
		TArray<FString> OutNames;
		for (const UEdGraphPin* Pin : InNode->GetInputPins())
		{
			if (Pin->LinkedTo.Num() > 0)
			{
				if (const URigMapperDefinitionEditorGraphNode* LinkedNode = Cast<URigMapperDefinitionEditorGraphNode>(Pin->LinkedTo[0]->GetOwningNode()))
				{
					OutNames.Add(LinkedNode->NodeName);
				}
			}
		}
		return OutNames;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigMapperDefinitionGraphSyncTest,
	"RigMapper.EditorGraph.SyncGraphFromDefinition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDefinitionGraphSyncTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphSync;

	URigMapperDefinition* Definition = MakeSyncDefinition();

	URigMapperDefinitionEditorGraph* Graph = NewObject<URigMapperDefinitionEditorGraph>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	Graph->Initialize(Definition);
	Graph->RebuildGraph();

	URigMapperDefinitionEditorGraphNode* BlendNode = Graph->FindFeatureNodeByName(TEXT("Blend"));
	if (!TestNotNull(TEXT("The blend node exists after the initial build"), BlendNode))
	{
		return false;
	}
	UEdGraphPin* FirstInputPin = BlendNode->GetInputPins()[0];

	// A sync with unchanged content must be gated by the content hash and do nothing at all -
	// observable as pin object identity, since a rebuild recreates the pins.
	Graph->SyncGraphFromDefinition();
	TestTrue(TEXT("A no-change sync keeps the existing pins"), BlendNode->GetInputPins()[0] == FirstInputPin);

	// Mutate the definition the way a bake would: reroute the weighted sum to a new input, drop the
	// old input entirely, drop the old output, and add a new SDK feature with its own output.
	Definition->Features.WeightedSums[0].Inputs.Reset();
	Definition->Features.WeightedSums[0].Inputs.Add(TEXT("SourceA"), 0.75);
	Definition->Features.WeightedSums[0].Inputs.Add(TEXT("SourceC"), 0.5);
	Definition->Inputs.Remove(TEXT("SourceB"));
	Definition->Inputs.Add(TEXT("SourceC"));
	Definition->Outputs.Remove(TEXT("TargetBlend"));

	FRigMapperSdkFeature Remap(TEXT("Remap"));
	Remap.Input = TEXT("SourceC");
	Remap.Keys.Add(FRigMapperSdkKey());
	Remap.Keys.Add(FRigMapperSdkKey());
	Remap.Keys[0].In = 0.0; Remap.Keys[0].Out = 0.0;
	Remap.Keys[1].In = 1.0; Remap.Keys[1].Out = 1.0;
	Definition->Features.SDKs.Add(Remap);
	Definition->Outputs.Add(TEXT("TargetRemap"), TEXT("Remap"));

	Graph->SyncGraphFromDefinition();

	// The sync is a full rebuild: the pre-sync node objects are gone, not patched.
	URigMapperDefinitionEditorGraphNode* BlendAfter = Graph->FindFeatureNodeByName(TEXT("Blend"));
	if (!TestNotNull(TEXT("The blend node exists after the resync"), BlendAfter))
	{
		return false;
	}
	TestTrue(TEXT("A resync rebuilds the graph from scratch"), BlendAfter != BlendNode);

	// Removed entries lose their nodes.
	TestNull(TEXT("The dropped input loses its node"), Graph->FindFeatureNodeByName(TEXT("SourceB")));
	TestNull(TEXT("The dropped output loses its node"), Graph->FindOutputNodeByName(TEXT("TargetBlend")));

	// Added entries gain nodes.
	TestNotNull(TEXT("The new input gains a node"), Graph->FindFeatureNodeByName(TEXT("SourceC")));
	TestNotNull(TEXT("The new output gains a node"), Graph->FindOutputNodeByName(TEXT("TargetRemap")));
	TestNotNull(TEXT("The new SDK feature gains a node"), Graph->FindFeatureNodeByName(TEXT("Remap")));

	// Changed features come back with their new parameters and connections.
	const URigMapperDefinitionEditorGraphNode_WeightedSum* WsNode = Cast<URigMapperDefinitionEditorGraphNode_WeightedSum>(BlendAfter);
	if (!TestNotNull(TEXT("The rebuilt node is still a weighted sum node"), WsNode))
	{
		return false;
	}
	TestEqual(TEXT("The rebuilt node has the new weights"), WsNode->WeightedInputs.Num(), 2);

	const TArray<FString> BlendLinkedInputs = GetLinkedInputNodeNames(BlendAfter);
	TestEqual(TEXT("The rebuilt node has two linked inputs"), BlendLinkedInputs.Num(), 2);
	TestTrue(TEXT("The rebuilt node is linked to the kept input"), BlendLinkedInputs.Contains(TEXT("SourceA")));
	TestTrue(TEXT("The rebuilt node is linked to the new input"), BlendLinkedInputs.Contains(TEXT("SourceC")));
	TestFalse(TEXT("The rebuilt node is no longer linked to the dropped input"), BlendLinkedInputs.Contains(TEXT("SourceB")));

	// The new output is wired to the new feature.
	URigMapperDefinitionEditorGraphNode* TargetRemapNode = Graph->FindOutputNodeByName(TEXT("TargetRemap"));
	if (!TestNotNull(TEXT("The new output node exists"), TargetRemapNode))
	{
		return false;
	}
	const TArray<FString> OutputLinkedInputs = GetLinkedInputNodeNames(TargetRemapNode);
	TestTrue(TEXT("The new output is linked to the new feature"), OutputLinkedInputs.Contains(TEXT("Remap")));

	// A second sync after the resync must again be a no-op.
	FirstInputPin = BlendAfter->GetInputPins()[0];
	Graph->SyncGraphFromDefinition();
	TestTrue(TEXT("A second sync keeps the resynced pins"), BlendAfter->GetInputPins()[0] == FirstInputPin);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
