// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraph.h"
#include "Misc/Guid.h"
#include "NiagaraCommon.h"
#include "NiagaraDeterministicIds.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeOutput.h"
#include "ShaderCompilerCore.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraGraphCreatedDuringLoadTest, "System.Plugins.Niagara.DeterministicIds.GraphCreatedDuringLoadChangeIdIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraGraphCreatedDuringLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::DeterministicIds;

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraGraphIdTest_%s"), *FGuid::NewGuid().ToString()));
	auto CreateGraphDuringLoad = [Package]()
	{
		// Stands in for the PostLoad and after-load fix-ups that create graphs.
		FLoadFixupScope LoadFixupScope(ELoadFixupSource::SavedData);
		UNiagaraGraph* Graph = NewObject<UNiagaraGraph>(Package, FName("Graph"));
		const FGuid ChangeId = Graph->GetChangeID();
		Graph->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Graph->MarkAsGarbage();
		return ChangeId;
	};

	TestEqual(TEXT("A graph created by a load fix-up at the same path gets the same ChangeId"), CreateGraphDuringLoad(), CreateGraphDuringLoad());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraGraphSyncDuringLoadTest, "System.Plugins.Niagara.DeterministicIds.GraphSyncDuringLoadChangeIdIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraGraphSyncDuringLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::DeterministicIds;

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraGraphIdTest_%s"), *FGuid::NewGuid().ToString()));
	auto SyncGraphDuringLoad = [Package]()
	{
		// The scope the deferred parameter definitions syncs run in after loading.
		FLoadFixupScope LoadFixupScope(ELoadFixupSource::SavedData);
		UNiagaraGraph* Graph = NewObject<UNiagaraGraph>(Package, FName("Graph"));
		Graph->MarkGraphRequiresSynchronization(TEXT("Test"));
		const FGuid ChangeId = Graph->GetChangeID();
		Graph->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Graph->MarkAsGarbage();
		return ChangeId;
	};

	TestEqual(TEXT("A graph synchronized by a load fix-up gets the same ChangeId at the same path"), SyncGraphDuringLoad(), SyncGraphDuringLoad());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraGraphBaseIdTest, "System.Plugins.Niagara.DeterministicIds.GraphBaseIdIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraGraphBaseIdTest::RunTest(const FString& Parameters)
{
	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: RebuildCachedCompileIds does nothing without shader compiling."));
		return true;
	}

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraGraphIdTest_%s"), *FGuid::NewGuid().ToString()));
	auto BuildBaseId = [Package]()
	{
		UNiagaraGraph* Graph = NewObject<UNiagaraGraph>(Package, FName("Graph"));
		FGraphNodeCreator<UNiagaraNodeOutput> OutputNodeCreator(*Graph);
		OutputNodeCreator.CreateNode()->SetUsage(ENiagaraScriptUsage::Module);
		OutputNodeCreator.Finalize();
		Graph->RebuildCachedCompileIds();
		const FGuid BaseId = Graph->GetBaseId(ENiagaraScriptUsage::Module, FGuid());
		Graph->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Graph->MarkAsGarbage();
		return BaseId;
	};

	// Checked first so that two missing BaseIds do not count as equal.
	const FGuid BaseId = BuildBaseId();
	TestTrue(TEXT("The graph has a BaseId for its output node"), BaseId.IsValid());
	TestEqual(TEXT("A graph rebuilt at the same path gets the same BaseId"), BuildBaseId(), BaseId);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
