// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Misc/Guid.h"
#include "NiagaraDeterministicIds.h"
#include "NiagaraSimulationStageBase.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDeterministicIdsLoadMergeIdTest, "System.Plugins.Niagara.DeterministicIds.MergeIdOfLoadCreatedObjectIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDeterministicIdsLoadMergeIdTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::DeterministicIds;

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraIdsTest_%s"), *FGuid::NewGuid().ToString()));
	auto CreateStageDuringLoad = [Package]()
	{
		FLoadFixupScope LoadFixupScope(ELoadFixupSource::SavedData);
		UNiagaraSimulationStageGeneric* Stage = NewObject<UNiagaraSimulationStageGeneric>(Package, FName("Stage"));
		const FGuid MergeId = Stage->GetMergeId();
		Stage->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Stage->MarkAsGarbage();
		return MergeId;
	};

	TestEqual(TEXT("A stage created by a load fix-up at the same path gets the same MergeId"), CreateStageDuringLoad(), CreateStageDuringLoad());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
