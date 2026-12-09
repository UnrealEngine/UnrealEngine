// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraNodeReroute.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraCreatedPinIdStableTest, "System.Plugins.Niagara.DeterministicIds.CreatedPinIdIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraCreatedPinIdStableTest::RunTest(const FString& Parameters)
{
	UNiagaraNodeReroute* Node = NewObject<UNiagaraNodeReroute>(GetTransientPackage());
	const FEdGraphPinType PinType = UEdGraphSchema_Niagara::TypeDefinitionToPinType(FNiagaraTypeDefinition::GetFloatDef());

	UEdGraphPin* FirstPin = Node->CreatePin(EGPD_Input, PinType, FName("Value"));
	const FGuid FirstPinId = FirstPin->PinId;
	Node->RemovePin(FirstPin);
	UEdGraphPin* RecreatedPin = Node->CreatePin(EGPD_Input, PinType, FName("Value"));

	TestEqual(TEXT("A pin recreated with the same direction and name gets the same id"), RecreatedPin->PinId, FirstPinId);
	Node->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraLoadedPinPersistentGuidTest, "System.Plugins.Niagara.DeterministicIds.PinLoadedWithoutPersistentGuidIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraLoadedPinPersistentGuidTest::RunTest(const FString& Parameters)
{
	// The node needs a graph: UNiagaraNode::PostLoad reads the schema for every pin.
	UNiagaraGraph* Graph = NewObject<UNiagaraGraph>(GetTransientPackage());
	UNiagaraNodeParameterMapSet* Node = NewObject<UNiagaraNodeParameterMapSet>(Graph);
	Node->AllocateDefaultPins();
	UEdGraphPin* Pin = Node->GetInputPin(0);
	if (!TestNotNull(TEXT("The node has an input pin"), Pin))
	{
		Graph->MarkAsGarbage();
		return false;
	}
	auto LoadWithoutPersistentGuid = [Node, Pin]()
	{
		Pin->PersistentGuid.Invalidate();
		Node->SetFlags(RF_NeedPostLoad);
		Node->ConditionalPostLoad();
		return Pin->PersistentGuid;
	};

	TestEqual(TEXT("A pin loaded without a persistent guid gets the same one every load"), LoadWithoutPersistentGuid(), LoadWithoutPersistentGuid());
	Graph->MarkAsGarbage();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
