// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "EdGraph/EdGraph.h"
#include "Misc/AssertionMacros.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraOverviewNode.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraOverviewNodeRemovedEmitterTest, "Niagara.Editor.SystemOverview.RemovedEmitterNode", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraOverviewNodeRemovedEmitterTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter()));
	const FNiagaraEmitterHandle& Handle = System->GetEmitterHandles()[0];
	const FGuid EmitterId = Handle.GetId();
	const FString EmitterName = Handle.GetName().ToString();

	UNiagaraSystemEditorData* EditorData = CastChecked<UNiagaraSystemEditorData>(System->GetEditorData());
	EditorData->SynchronizeOverviewGraphWithSystem(*System);
	UEdGraph* OverviewGraph = EditorData->GetSystemOverviewGraph();
	TArray<UNiagaraOverviewNode*> Nodes;
	OverviewGraph->GetNodesOfClass<UNiagaraOverviewNode>(Nodes);
	UNiagaraOverviewNode** FoundNode = Nodes.FindByPredicate([EmitterId](const UNiagaraOverviewNode* Node) { return Node->GetEmitterHandleGuid() == EmitterId; });
	if (!TestNotNull(TEXT("The emitter has an overview node"), FoundNode))
	{
		return false;
	}
	TStrongObjectPtr<UNiagaraOverviewNode> EmitterNode(*FoundNode);
	TestEqual(TEXT("The node is titled with the emitter name"), EmitterNode->GetNodeTitle(ENodeTitleType::FullTitle).ToString(), EmitterName);

	UE::Niagara::AssetOperations::DeleteEmitters(*System, { EmitterId }, false);
	TestFalse(TEXT("Removing the emitter removes its node from the graph"), OverviewGraph->Nodes.Contains(EmitterNode.Get()));

	// The graph panel builds the widget of a node added earlier in the frame on its next paint, after the node is removed
	// Ensures report once per call site, so re-arm them in case an earlier test hit these
	ResetEnsureState();
	const FText UnknownEmitter = NSLOCTEXT("NiagaraOverviewNodeStackItem", "UnknownEmitterName", "Unknown Emitter");
	TestEqual(TEXT("A removed node is titled as an unknown emitter"), EmitterNode->GetNodeTitle(ENodeTitleType::FullTitle).ToString(), UnknownEmitter.ToString());
	EmitterNode->GetNodeTitleColor();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
