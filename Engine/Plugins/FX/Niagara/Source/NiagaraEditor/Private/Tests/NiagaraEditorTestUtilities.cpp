// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraEditorTestUtilities.h"
#include "Misc/AutomationTest.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "NiagaraSystemFactoryNew.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraEditorUtilities.h"

#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_Niagara.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Editor/Transactor.h"
#include "NiagaraCommon.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNode.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraNodeWithDynamicPins.h"
#include "NiagaraScript.h"
#include "NiagaraScriptFactoryNew.h"
#include "NiagaraScriptSource.h"
#include "NiagaraTypes.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

#include "Modules/ModuleManager.h"
#include "AssetRegistry/AssetRegistryModule.h"

UNiagaraEmitter* FNiagaraEditorTestUtilities::CreateEmptyTestEmitter()
{
	UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	UNiagaraEmitterFactoryNew::InitializeEmitter(Emitter, false);

	return Emitter;
}

UNiagaraSystem* FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(UNiagaraEmitter* Emitter)
{
	UNiagaraSystem* System = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	// Exercise the same System State setup as newly created editor systems.
	UNiagaraSystemFactoryNew::InitializeSystem(System, true);
	FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Emitter, Emitter->GetExposedVersion().VersionGuid);
	return System;
}

TSharedRef<FNiagaraSystemViewModel> FNiagaraEditorTestUtilities::CreateTestSystemViewModelForEmitter(UNiagaraEmitter* Emitter)
{
	UNiagaraSystem* System = CreateTestSystemForEmitter(Emitter);

	FNiagaraSystemViewModelOptions SystemViewModelOptions;
	SystemViewModelOptions.bCanAutoCompile = false;
	SystemViewModelOptions.bCanSimulate = false;

	TSharedRef<FNiagaraSystemViewModel> SystemViewModel = MakeShared<FNiagaraSystemViewModel>();
	SystemViewModel->Initialize(*System, SystemViewModelOptions);

	return SystemViewModel;
}

UNiagaraEmitter* FNiagaraEditorTestUtilities::LoadEmitter(FString AssetPath)
{
	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	const FAssetData AssetData = AssetRegistryModule.Get().GetAssetByObjectPath(FSoftObjectPath(AssetPath));
	return Cast<UNiagaraEmitter>(AssetData.GetAsset());
}

FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer::FScopedTestTransactionBuffer()
{
	check(GEditor != nullptr);
	OriginalTransactor.Reset(GEditor->Trans.Get());
	Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
	GEditor->Trans = Transactions.Get();
}

FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer::~FScopedTestTransactionBuffer()
{
	if (GEditor != nullptr)
	{
		GEditor->Trans = OriginalTransactor.Get();
	}
	Transactions.Reset();
	OriginalTransactor.Reset();
}

int32 FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer::GetQueueLength() const
{
	return Transactions->GetQueueLength();
}

FText FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer::GetUndoTitle(int32 QueueIndex) const
{
	if (QueueIndex < 0 || QueueIndex >= Transactions->GetQueueLength())
	{
		return FText::GetEmpty();
	}
	const FTransaction* Transaction = Transactions->GetTransaction(QueueIndex);
	return Transaction != nullptr ? Transaction->GetTitle() : FText::GetEmpty();
}

bool FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer::Undo()
{
	// A test that swapped the transactor again would otherwise undo in a buffer this scope does not own.
	if (!ensureMsgf(GEditor->Trans.Get() == Transactions.Get(), TEXT("The editor transactor changed while a test transaction buffer was active.")))
	{
		return false;
	}
	return GEditor->UndoTransaction();
}

bool FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer::Redo()
{
	if (!ensureMsgf(GEditor->Trans.Get() == Transactions.Get(), TEXT("The editor transactor changed while a test transaction buffer was active.")))
	{
		return false;
	}
	return GEditor->RedoTransaction();
}

void FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer::Reset()
{
	Transactions->Reset(NSLOCTEXT("NiagaraEditorTestUtilities", "ResetTestTransactions", "Reset test transactions"));
}

bool FNiagaraEditorTestUtilities::IsEditorTransactionActive()
{
	return GEditor != nullptr && GEditor->IsTransactionActive();
}

UNiagaraSystem* FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(FGuid& OutEmitterHandleId)
{
	UNiagaraEmitter* Emitter = CreateEmptyTestEmitter();
	UNiagaraSystem* System = CreateTestSystemForEmitter(Emitter);
	const TArray<FNiagaraEmitterHandle>& EmitterHandles = System->GetEmitterHandles();
	OutEmitterHandleId = EmitterHandles.Num() == 1 ? EmitterHandles[0].GetId() : FGuid();
	return System;
}

UNiagaraNodeOutput* FNiagaraEditorTestUtilities::FindTestOutputNode(UNiagaraSystem& System, const FGuid& EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId)
{
	UNiagaraScriptSource* Source = nullptr;
	if (UNiagaraScript::IsSystemScript(Usage))
	{
		UNiagaraScript* SystemScript = System.GetSystemSpawnScript();
		Source = SystemScript != nullptr ? Cast<UNiagaraScriptSource>(SystemScript->GetLatestSource()) : nullptr;
	}
	else
	{
		for (const FNiagaraEmitterHandle& EmitterHandle : System.GetEmitterHandles())
		{
			if (EmitterHandle.GetId() == EmitterHandleId)
			{
				const FVersionedNiagaraEmitterData* EmitterData = EmitterHandle.GetEmitterData();
				Source = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
				break;
			}
		}
	}
	return Source != nullptr && Source->NodeGraph != nullptr ? Source->NodeGraph->FindEquivalentOutputNode(Usage, UsageId) : nullptr;
}

UNiagaraNodeFunctionCall* FNiagaraEditorTestUtilities::AddTestModule(UNiagaraNodeOutput& OutputNode, UNiagaraScript& ModuleScript, int32 Index)
{
	return FNiagaraStackGraphUtilities::AddScriptModuleToStack(&ModuleScript, OutputNode, Index);
}

namespace NiagaraEditorTestUtilitiesPrivate
{
	/** Removes a dynamic parameter pin together with the graph parameter it declared, so no stale script variable stays behind. */
	void RemoveParameterPin(UNiagaraGraph& Graph, UNiagaraNode& Node, EEdGraphPinDirection Direction, const FNiagaraVariable& Parameter)
	{
		FPinCollectorArray Pins;
		if (Direction == EGPD_Output)
		{
			Node.GetOutputPins(Pins);
		}
		else
		{
			Node.GetInputPins(Pins);
		}
		for (UEdGraphPin* Pin : Pins)
		{
			if (!UNiagaraNodeWithDynamicPins::IsAddPin(Pin) && Pin->PinName == Parameter.GetName())
			{
				// Map get nodes drop the paired default value pin from OnPinRemoved.
				Node.RemovePin(Pin);
				break;
			}
		}
		Graph.RemoveParameter(Parameter);
	}
}

UNiagaraScript* FNiagaraEditorTestUtilities::CreateTestModuleScript(const TArray<FNiagaraVariable>& Inputs)
{
	UNiagaraScript* ModuleScript = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	ModuleScript->Usage = ENiagaraScriptUsage::Module;
	UNiagaraScriptFactoryNew::InitializeScript(ModuleScript);

	UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(ModuleScript->GetLatestSource());
	UNiagaraGraph* Graph = Source != nullptr ? Source->NodeGraph.Get() : nullptr;
	TArray<UNiagaraNodeParameterMapGet*> GetNodes;
	TArray<UNiagaraNodeParameterMapSet*> SetNodes;
	if (Graph != nullptr)
	{
		Graph->GetNodesOfClass(GetNodes);
		Graph->GetNodesOfClass(SetNodes);
	}
	if (!ensureMsgf(Graph != nullptr && GetNodes.Num() == 1 && SetNodes.Num() == 1, TEXT("The module script factory no longer builds one map get and one map set node.")))
	{
		return ModuleScript;
	}

	// These names mirror the placeholders UNiagaraScriptFactoryNew::InitializeScript creates for a module.
	NiagaraEditorTestUtilitiesPrivate::RemoveParameterPin(*Graph, *GetNodes[0], EGPD_Output, FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.InputArg")));
	NiagaraEditorTestUtilitiesPrivate::RemoveParameterPin(*Graph, *SetNodes[0], EGPD_Input, FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.DummyFloat")));

	// Stack input discovery only sees reads reachable from the module output, so each input is copied into a module local.
	const UEdGraphSchema_Niagara* Schema = GetDefault<UEdGraphSchema_Niagara>();
	for (const FNiagaraVariable& Input : Inputs)
	{
		UEdGraphPin* ReadPin = GetNodes[0]->RequestNewTypedPin(EGPD_Output, Input.GetType(), Input.GetName());
		FString LocalName = Input.GetName().ToString();
		LocalName.RemoveFromStart(TEXT("Module."));
		UEdGraphPin* WritePin = SetNodes[0]->RequestNewTypedPin(EGPD_Input, Input.GetType(), FName(*(TEXT("Local.Module.") + LocalName)));
		if (ReadPin != nullptr && WritePin != nullptr)
		{
			Schema->TryCreateConnection(ReadPin, WritePin);
		}
	}
	Graph->NotifyGraphChanged();
	return ModuleScript;
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTestOutputUsageTest, "System.Plugins.Niagara.EditorTestUtilities.EquivalentSpawnUsage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTestOutputUsageTest::RunTest(const FString& Parameters)
{
	FGuid EmitterHandleId;
	UNiagaraSystem* System = FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterHandleId);
	ASSERT_TRUE(EmitterHandleId.IsValid(), TEXT("The fixture must contain its emitter."));
	const FVersionedNiagaraEmitterData* EmitterData = System->GetEmitterHandles()[0].GetEmitterData();
	ASSERT_TRUE(EmitterData != nullptr, TEXT("The fixture emitter must have version data."));
	UNiagaraScript* SpawnScript = EmitterData->SpawnScriptProps.Script;
	UNiagaraNodeOutput* Output = FNiagaraEditorTestUtilities::FindTestOutputNode(*System, EmitterHandleId, SpawnScript->GetUsage(), SpawnScript->GetUsageId());
	ASSERT_TRUE(Output != nullptr, TEXT("The fixture's spawn script usage must resolve to its output."));
	TestEqual(TEXT("The non-interpolated usage resolves to the same output"), FNiagaraEditorTestUtilities::FindTestOutputNode(*System, EmitterHandleId, ENiagaraScriptUsage::ParticleSpawnScript, SpawnScript->GetUsageId()), Output);
	TestNull(TEXT("A different usage ID does not match"), FNiagaraEditorTestUtilities::FindTestOutputNode(*System, EmitterHandleId, SpawnScript->GetUsage(), FGuid::NewGuid()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDelegateArgumentSnapshotTest, "System.Plugins.Niagara.EditorTestUtilities.ArrayViewSnapshot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDelegateArgumentSnapshotTest::RunTest(const FString& Parameters)
{
	TMulticastDelegate<void(TConstArrayView<FName>, const TArrayView<FName>&)> Delegate;
	FNiagaraEditorTestUtilities::TScopedDelegateCounter Counter(Delegate);
	TArray<FName> Names = { FName("Before") };
	TArrayView<FName> MutableView(Names);
	Delegate.Broadcast(Names, MutableView);
	Names[0] = FName("After");

	ASSERT_TRUE(Counter.LastArguments.IsSet(), TEXT("The broadcast must record its arguments."));
	TestEqual(TEXT("A const view records the broadcast-time value"), Counter.LastArguments->Get<0>()[0], FName("Before"));
	TestEqual(TEXT("A view passed by reference records the broadcast-time value"), Counter.LastArguments->Get<1>()[0], FName("Before"));
	Names.Reset();
	TestEqual(TEXT("The const view snapshot owns its storage"), Counter.LastArguments->Get<0>().Num(), 1);
	TestEqual(TEXT("The mutable view snapshot owns its storage"), Counter.LastArguments->Get<1>().Num(), 1);
	return true;
}

#endif
