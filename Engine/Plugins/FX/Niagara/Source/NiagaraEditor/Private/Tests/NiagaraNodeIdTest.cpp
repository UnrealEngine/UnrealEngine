// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraph.h"
#include "Misc/Guid.h"
#include "NiagaraDeterministicIds.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeReroute.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraNodeChangeIdDuringLoadTest, "System.Plugins.Niagara.DeterministicIds.NodeChangeIdDuringLoadIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraNodeChangeIdDuringLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::DeterministicIds;

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraNodeIdTest_%s"), *FGuid::NewGuid().ToString()));
	UNiagaraNodeReroute* Node = NewObject<UNiagaraNodeReroute>(Package, FName("Node"));
	const FGuid SavedChangeId(1, 2, 3, 4);

	FLoadFixupScope LoadFixupScope(ELoadFixupSource::SavedData);
	Node->ForceChangeId(SavedChangeId, false);
	Node->MarkNodeRequiresSynchronization(TEXT("Test"), false);
	const FGuid FirstChangeId = Node->GetChangeId();
	Node->ForceChangeId(SavedChangeId, false);
	Node->MarkNodeRequiresSynchronization(TEXT("Test"), false);

	TestEqual(TEXT("A node synchronized by a load fix-up from the same saved id gets the same ChangeId"), Node->GetChangeId(), FirstChangeId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraNodeLoadedChangeIdTest, "System.Plugins.Niagara.DeterministicIds.NodeLoadedWithoutChangeIdIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraNodeLoadedChangeIdTest::RunTest(const FString& Parameters)
{
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraNodeIdTest_%s"), *FGuid::NewGuid().ToString()));
	UNiagaraNodeReroute* Node = NewObject<UNiagaraNodeReroute>(Package, FName("Node"));
	auto LoadWithoutChangeId = [Node]()
	{
		// ConditionalPostLoad does not set IsRoutingPostLoad; the loader's PostLoad loop does.
		TGuardValue<bool> RoutingPostLoadGuard(FUObjectThreadContext::Get().IsRoutingPostLoad, true);
		Node->ForceChangeId(FGuid(), false);
		Node->SetFlags(RF_NeedPostLoad);
		Node->ConditionalPostLoad();
		return Node->GetChangeId();
	};

	TestEqual(TEXT("A node loaded without a ChangeId gets the same one every load"), LoadWithoutChangeId(), LoadWithoutChangeId());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraNodePlacedDuringLoadGuidTest, "System.Plugins.Niagara.DeterministicIds.NodePlacedDuringLoadGuidIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraNodePlacedDuringLoadGuidTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::DeterministicIds;

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraNodeIdTest_%s"), *FGuid::NewGuid().ToString()));
	auto PlaceNodeDuringLoad = [Package]()
	{
		UNiagaraGraph* Graph = NewObject<UNiagaraGraph>(Package, FName("Graph"));
		FGuid NodeGuid;
		{
			FLoadFixupScope LoadFixupScope(ELoadFixupSource::SavedData);
			FGraphNodeCreator<UNiagaraNodeReroute> NodeCreator(*Graph);
			UNiagaraNodeReroute* Node = NodeCreator.CreateNode();
			NodeCreator.Finalize();
			NodeGuid = Node->NodeGuid;
		}
		Graph->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Graph->MarkAsGarbage();
		return NodeGuid;
	};

	TestEqual(TEXT("A node placed by a load fix-up in a fresh graph at the same path gets the same NodeGuid"), PlaceNodeDuringLoad(), PlaceNodeDuringLoad());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
