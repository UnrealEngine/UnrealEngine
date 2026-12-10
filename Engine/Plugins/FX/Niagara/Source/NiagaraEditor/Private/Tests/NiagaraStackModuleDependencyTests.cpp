// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraEventHandlerAssetOperations.h"
#include "Misc/AssertionMacros.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEventHandlerHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackRoot.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraStackEventHandlerModuleDependencyTest, "Niagara.Editor.Stack.ModuleDependencies.EventHandler", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraStackEventHandlerModuleDependencyTest::RunTest(const FString& Parameters)
{
	UNiagaraScript* AddVelocity = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocity.AddVelocity"));
	const FVersionedNiagaraScriptData* AddVelocityData = AddVelocity != nullptr ? AddVelocity->GetLatestScriptData() : nullptr;
	if (!TestNotNull(TEXT("The Add Velocity module loads"), AddVelocityData) || !TestTrue(TEXT("Add Velocity has required dependencies"), AddVelocityData->RequiredDependencies.Num() > 0))
	{
		return false;
	}

	UNiagaraEmitter* Emitter = FNiagaraEditorTestUtilities::CreateEmptyTestEmitter();
	Emitter->bIsInheritable = false;
	const FNiagaraEventHandlerHandle EventHandler = UE::Niagara::AssetOperations::CreateEventHandler(FNiagaraEmitterHandle(*Emitter, Emitter->GetExposedVersion().VersionGuid), FNiagaraEventScriptProperties(), false);
	if (!TestTrue(TEXT("The event handler is created"), EventHandler.IsValid()))
	{
		return false;
	}

	UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Emitter->GetLatestEmitterData()->GraphSource);
	UNiagaraNodeOutput* EventOutput = Source != nullptr ? Source->NodeGraph->FindOutputNode(ENiagaraScriptUsage::ParticleEventScript, EventHandler.GetScript()->GetUsageId()) : nullptr;
	if (!TestNotNull(TEXT("The event handler has an output node"), EventOutput))
	{
		return false;
	}
	UNiagaraNodeFunctionCall* ModuleNode = FNiagaraStackGraphUtilities::AddScriptModuleToStack(AddVelocity, *EventOutput);
	if (!TestNotNull(TEXT("Add Velocity is added to the event handler"), ModuleNode))
	{
		return false;
	}

	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter));
	FNiagaraSystemViewModelOptions Options;
	Options.bCanAutoCompile = false;
	Options.bCanSimulate = false;
	Options.bCompileForEdit = false;
	TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();

	// Ensures report once per call site, so re-arm them in case an earlier test hit this one
	ResetEnsureState();
	Model->Initialize(*System, Options);

	TArray<UNiagaraStackModuleItem*> ModuleItems;
	Model->GetEmitterHandleViewModels()[0]->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(ModuleItems, true);
	// The system holds a copy of the emitter, so match the module by script and stage
	const bool bHasEventModuleItem = ModuleItems.ContainsByPredicate([AddVelocity](const UNiagaraStackModuleItem* Item) { return Item->GetModuleNode().FunctionScript == AddVelocity && Item->GetOutputNode() != nullptr && Item->GetOutputNode()->GetUsage() == ENiagaraScriptUsage::ParticleEventScript; });
	TestTrue(TEXT("The event handler's Add Velocity has a stack item"), bHasEventModuleItem);

	Model->Cleanup();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
