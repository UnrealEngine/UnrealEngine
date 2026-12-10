// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraScratchPadAssetOperations.h"
#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScratchPadContainer.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraScratchPadScriptViewModel.h"
#include "ViewModels/NiagaraScratchPadViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

BEGIN_DEFINE_SPEC(FNiagaraScratchPadAssetOperationsSpec, "Niagara.Editor.AssetOperations.ScratchPad", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
	TStrongObjectPtr<UNiagaraSystem> System;
	FGuid EmitterId;
	const FNiagaraEmitterHandle& GetEmitterHandle() const { return System->GetEmitterHandles()[0]; }
	UNiagaraScript* ScratchPad = nullptr;
	UNiagaraNodeFunctionCall* Caller = nullptr;
	UNiagaraScript* Source = nullptr;
END_DEFINE_SPEC(FNiagaraScratchPadAssetOperationsSpec)

void FNiagaraScratchPadAssetOperationsSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;

	BeforeEach([this]()
	{
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterId));
		// Load fixups replace the emitter's graph, so they run before the stack is built, and outside the first tested transaction.
		System->EnsureFullyLoaded();
		// A scratch pad is a module script the system owns and lists, called from one of its stacks.
		ScratchPad = FNiagaraEditorTestUtilities::CreateTestModuleScript({});
		ScratchPad->Rename(nullptr, System.Get(), REN_DontCreateRedirectors);
		ScratchPad->ClearFlags(RF_Transient);
		System->ScratchPadScripts.Add(ScratchPad);
		UNiagaraNodeOutput* Output = FNiagaraEditorTestUtilities::FindTestOutputNode(*System, EmitterId, ENiagaraScriptUsage::ParticleUpdateScript);
		Caller = Output != nullptr ? FNiagaraEditorTestUtilities::AddTestModule(*Output, *ScratchPad) : nullptr;
		// A script from outside the system to copy in, built before the baseline as building it records transactions of its own.
		Source = FNiagaraEditorTestUtilities::CreateTestModuleScript({});
		Transactions->Reset();
	});

	AfterEach([this]()
	{
		System->KillAllActiveCompilations();
		// The shared merge cache must not retain keys for transient fixture emitters after teardown.
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		System.Reset();
		Transactions.Reset();
		ScratchPad = nullptr;
		Caller = nullptr;
		Source = nullptr;
		EmitterId.Invalidate();
	});

	It("Adding copies a script into the owner's scratch pads under a name, in one transaction that undo and redo replay", [this]()
	{
		UNiagaraScript* Added = AddScratchPad(*System, System->ScratchPadScripts, *Source, TEXT("Added"), false);
		if (!TestNotNull(TEXT("The copy is added"), Added))
		{
			return;
		}
		TestTrue(TEXT("It is a copy the system owns"), Added != Source && Added->GetOuter() == System.Get() && !Added->HasAnyFlags(RF_Transient | RF_Public | RF_Standalone));
		TestEqual(TEXT("It has the name"), Added->GetFName(), FName(TEXT("Added")));
		TestTrue(TEXT("The system lists it"), System->ScratchPadScripts.Contains(Added));
		if (TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1))
		{
			TestEqual(TEXT("Titled as an add"), Transactions->GetUndoTitle(0).ToString(), FString(TEXT("Add scratch pad script")));
		}
		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestFalse(TEXT("Undo unlists it"), System->ScratchPadScripts.Contains(Added));
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestTrue(TEXT("Redo lists it"), System->ScratchPadScripts.Contains(Added));
	});

	It("Refuses a name in use before writing, unless asked for a unique one", [this]()
	{
		const int32 NumScratchPads = System->ScratchPadScripts.Num();
		for (const FName Name : { ScratchPad->GetFName(), System->GetSystemSpawnScript()->GetFName() })
		{
			FText Reason;
			TestFalse(FString::Printf(TEXT("'%s' cannot name a new scratch pad"), *Name.ToString()), CanNameScratchPad(*System, System->ScratchPadScripts, Name, Reason));
			TestFalse(TEXT("Saying why"), Reason.IsEmpty());
			TestNull(TEXT("Adding under it is refused"), AddScratchPad(*System, System->ScratchPadScripts, *Source, Name, false));
		}
		TestEqual(TEXT("Nothing is added"), System->ScratchPadScripts.Num(), NumScratchPads);
		TestEqual(TEXT("No transaction is recorded"), Transactions->GetQueueLength(), 0);

		UNiagaraScript* Unique = AddScratchPad(*System, System->ScratchPadScripts, *Source, ScratchPad->GetFName(), true);
		TestTrue(TEXT("Asked for a unique name, the copy is added under another"), Unique != nullptr && Unique->GetFName() != ScratchPad->GetFName() && System->ScratchPadScripts.Contains(Unique));
	});

	It("A removed scratch pad's name is free, and the removed script is moved aside for undo to restore", [this]()
	{
		const FName Name = ScratchPad->GetFName();
		RemoveScratchPad(*System, System->ScratchPadScripts, *ScratchPad);
		FText Reason;
		TestTrue(TEXT("The removed scratch pad's name is free"), CanNameScratchPad(*System, System->ScratchPadScripts, Name, Reason));
		UNiagaraScript* Added = AddScratchPad(*System, System->ScratchPadScripts, *Source, Name, false);
		TestTrue(TEXT("The copy takes the name"), Added != nullptr && Added->GetFName() == Name);
		TestNotEqual(TEXT("The removed script is renamed aside"), ScratchPad->GetFName(), Name);

		TestTrue(TEXT("Undo the add"), Transactions->Undo());
		TestEqual(TEXT("Undo gives the removed script its name back"), ScratchPad->GetFName(), Name);
		TestTrue(TEXT("Undo the removal"), Transactions->Undo());
		TestTrue(TEXT("Undo lists it again"), System->ScratchPadScripts.Contains(ScratchPad));
	});

	It("Removing a scratch pad unlists it and has the calls to it call nothing, in one transaction that undo and redo replay", [this]()
	{
		if (!TestNotNull(TEXT("The scratch pad is called"), Caller))
		{
			return;
		}
		RemoveScratchPad(*System, System->ScratchPadScripts, *ScratchPad);
		TestFalse(TEXT("The system no longer lists it"), System->ScratchPadScripts.Contains(ScratchPad));
		TestTrue(TEXT("The call calls nothing"), Caller->FunctionScript == nullptr);
		if (TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1))
		{
			TestEqual(TEXT("Titled as the scratch pad panel's delete"), Transactions->GetUndoTitle(0).ToString(), FString(TEXT("Delete scratch pad script")));
		}

		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestTrue(TEXT("Undo lists it again"), System->ScratchPadScripts.Contains(ScratchPad));
		TestTrue(TEXT("And the call calls it again"), Caller->FunctionScript == ScratchPad);
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestFalse(TEXT("Redo unlists it"), System->ScratchPadScripts.Contains(ScratchPad));
		TestTrue(TEXT("And the call calls nothing"), Caller->FunctionScript == nullptr);
	});

	It("Deleting a scratch pad removes the modules calling it from their stacks, in one transaction that undo and redo replay", [this]()
	{
		if (!TestNotNull(TEXT("The scratch pad is called"), Caller))
		{
			return;
		}
		UEdGraph* Graph = Caller->GetGraph();
		RemoveScratchPadAndCallers(*System, *System, System->ScratchPadScripts, *ScratchPad);
		TestFalse(TEXT("The system no longer lists it"), System->ScratchPadScripts.Contains(ScratchPad));
		TestFalse(TEXT("The module calling it leaves the stack"), Graph->Nodes.Contains(Caller));
		if (TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1))
		{
			TestEqual(TEXT("Titled as the scratch pad panel's delete"), Transactions->GetUndoTitle(0).ToString(), FString(TEXT("Delete scratch pad script")));
		}

		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestTrue(TEXT("Undo lists it again"), System->ScratchPadScripts.Contains(ScratchPad));
		TestTrue(TEXT("And puts the module calling it back"), Graph->Nodes.Contains(Caller) && Caller->FunctionScript == ScratchPad);
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestFalse(TEXT("Redo removes the module again"), Graph->Nodes.Contains(Caller));
	});

	It("Refreshing the calls to a script has their graphs synchronize, in one transaction", [this]()
	{
		if (!TestNotNull(TEXT("The scratch pad is called"), Caller))
		{
			return;
		}
		const FGuid ChangeId = Caller->GetNiagaraGraph()->GetChangeID();
		RefreshScriptCallers(*ScratchPad, TEXT("Scratch pad test"));
		TestNotEqual(TEXT("The calling graph changes, so it recompiles"), Caller->GetNiagaraGraph()->GetChangeID(), ChangeId);
		TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1);
		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestTrue(TEXT("The call still calls the script"), Caller->FunctionScript == ScratchPad);
	});

	It("The scratch pad panel creates, duplicates and deletes through the same operations, which undo restores", [this]()
	{
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Options.MessageLogGuid = FGuid::NewGuid();
		TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(*System, Options);
		UNiagaraScratchPadViewModel* Panel = Model->GetScriptScratchPadViewModel();
		Transactions->Reset();
		const int32 NumScratchPads = System->ScratchPadScripts.Num();

		TSharedPtr<FNiagaraScratchPadScriptViewModel> Created;
		{
			const FScopedTransaction Create(NSLOCTEXT("NiagaraScratchPadAssetOperationsTests", "Create", "Create scratch pad"));
			Created = Panel->CreateNewScript(ENiagaraScriptUsage::Module, ENiagaraScriptUsage::ParticleUpdateScript, FNiagaraTypeDefinition());
		}
		UNiagaraScript* CreatedScript = Created.IsValid() ? Created->GetOriginalScript() : nullptr;
		if (!TestNotNull(TEXT("The panel creates a scratch pad"), CreatedScript) || !TestTrue(TEXT("The system lists it"), System->ScratchPadScripts.Contains(CreatedScript)))
		{
			Model->Cleanup();
			return;
		}
		TestTrue(TEXT("It is the system's, and saved with it"), CreatedScript->GetOuter() == System.Get() && !CreatedScript->HasAnyFlags(RF_Transient));

		TSharedPtr<FNiagaraScratchPadScriptViewModel> Duplicate;
		{
			const FScopedTransaction Paste(NSLOCTEXT("NiagaraScratchPadAssetOperationsTests", "Duplicate", "Duplicate scratch pad"));
			Duplicate = Panel->CreateNewScriptAsDuplicate(CreatedScript);
		}
		UNiagaraScript* DuplicateScript = Duplicate.IsValid() ? Duplicate->GetOriginalScript() : nullptr;
		TestTrue(TEXT("The panel duplicates it under a unique name"), DuplicateScript != nullptr && DuplicateScript != CreatedScript && DuplicateScript->GetFName() != CreatedScript->GetFName() && System->ScratchPadScripts.Contains(DuplicateScript));

		if (Duplicate.IsValid())
		{
			Panel->SetActiveScriptViewModel(Duplicate.ToSharedRef());
			Panel->DeleteActiveScript();
			TestFalse(TEXT("The panel deletes it"), System->ScratchPadScripts.Contains(DuplicateScript));
		}
		TestEqual(TEXT("Each panel action is one transaction"), Transactions->GetQueueLength(), 3);

		TestTrue(TEXT("Undo the delete"), Transactions->Undo());
		TestTrue(TEXT("Undo lists the duplicate again"), System->ScratchPadScripts.Contains(DuplicateScript));
		TestTrue(TEXT("Undo the duplicate"), Transactions->Undo());
		TestTrue(TEXT("Undo the create"), Transactions->Undo());
		TestEqual(TEXT("Undo leaves the system's scratch pads as they were"), System->ScratchPadScripts.Num(), NumScratchPads);
		Model->Cleanup();
	});

	It("The scratch pad panel's delete removes the modules calling it and resets the inputs it is the dynamic input of, which undo restores", [this]()
	{
		UNiagaraNodeOutput* Output = FNiagaraEditorTestUtilities::FindTestOutputNode(*System, EmitterId, ENiagaraScriptUsage::ParticleUpdateScript);
		UNiagaraScript* Host = FNiagaraEditorTestUtilities::CreateTestModuleScript({ FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.Value")) });
		UNiagaraNodeFunctionCall* HostNode = Output != nullptr ? FNiagaraEditorTestUtilities::AddTestModule(*Output, *Host) : nullptr;
		if (!TestNotNull(TEXT("The scratch pad is in the stack"), Caller) || !TestNotNull(TEXT("A module with an input is in the stack"), HostNode))
		{
			return;
		}
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Options.MessageLogGuid = FGuid::NewGuid();
		TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(*System, Options);
		UNiagaraScratchPadViewModel* Panel = Model->GetScriptScratchPadViewModel();

		TSharedPtr<FNiagaraScratchPadScriptViewModel> DynamicInput = Panel->CreateNewScript(ENiagaraScriptUsage::DynamicInput, ENiagaraScriptUsage::ParticleUpdateScript, FNiagaraTypeDefinition::GetFloatDef());
		TSharedPtr<FNiagaraScratchPadScriptViewModel> Module = Panel->GetViewModelForScript(ScratchPad);
		const FNiagaraParameterHandle AliasedInput = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle(TEXT("Value")), HostNode);
		UEdGraphPin& Override = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*HostNode, AliasedInput, FNiagaraTypeDefinition::GetFloatDef(), FGuid(), FGuid());
		UNiagaraNodeFunctionCall* DynamicNode = nullptr;
		if (DynamicInput.IsValid())
		{
			FNiagaraStackGraphUtilities::SetDynamicInputForFunctionInput(Override, DynamicInput->GetOriginalScript(), DynamicNode);
		}
		if (!TestNotNull(TEXT("The module input takes the dynamic input scratch pad"), DynamicNode) || !TestTrue(TEXT("The panel has both scratch pads"), Module.IsValid() && DynamicInput.IsValid()))
		{
			Model->Cleanup();
			return;
		}
		UEdGraph* Graph = HostNode->GetGraph();
		Transactions->Reset();

		Panel->SetActiveScriptViewModel(Module.ToSharedRef());
		Panel->DeleteActiveScript();
		TestFalse(TEXT("Deleting the module scratch pad removes the module calling it"), Graph->Nodes.Contains(Caller));
		Panel->SetActiveScriptViewModel(DynamicInput.ToSharedRef());
		Panel->DeleteActiveScript();
		TestFalse(TEXT("Deleting the dynamic input scratch pad removes its call"), Graph->Nodes.Contains(DynamicNode));
		TestNull(TEXT("And resets the input it drove"), FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*HostNode, AliasedInput));
		TestEqual(TEXT("Each delete is one transaction"), Transactions->GetQueueLength(), 2);

		TestTrue(TEXT("Undo the dynamic input delete"), Transactions->Undo());
		TestTrue(TEXT("Undo puts the dynamic input back on the input"), Graph->Nodes.Contains(DynamicNode) && FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*HostNode, AliasedInput) != nullptr);
		TestTrue(TEXT("Undo the module delete"), Transactions->Undo());
		TestTrue(TEXT("Undo puts the module back"), Graph->Nodes.Contains(Caller) && System->ScratchPadScripts.Contains(ScratchPad));
		Model->Cleanup();
	});

	It("Moving a scratch pad to the emitter calling it and back keeps the calls, in one transaction each that undo and redo replay", [this]()
	{
		const FNiagaraEmitterHandle* Handle = System->GetEmitterHandles().FindByPredicate([this](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterId; });
		UNiagaraScratchPadContainer* EmitterScratchPads = Handle != nullptr && Handle->GetEmitterData() != nullptr ? Handle->GetEmitterData()->ScratchPads.Get() : nullptr;
		if (!TestNotNull(TEXT("The scratch pad is called"), Caller) || !TestNotNull(TEXT("The emitter has a scratch pad list"), EmitterScratchPads))
		{
			return;
		}
		const FName Name = ScratchPad->GetFName();
		FText Reason;
		TestTrue(TEXT("A scratch pad only the emitter calls can become the emitter's"), CanMoveScratchPad(*System, *ScratchPad, GetEmitterHandle(), Reason));
		TestFalse(TEXT("It is already the system's"), CanMoveScratchPad(*System, *ScratchPad, FNiagaraEmitterHandle(), Reason));

		MoveScratchPad(*System, *ScratchPad, GetEmitterHandle());
		TestTrue(TEXT("The emitter lists and owns it"), EmitterScratchPads->Scripts.Contains(ScratchPad) && ScratchPad->GetOuter() == EmitterScratchPads);
		TestFalse(TEXT("The system no longer lists it"), System->ScratchPadScripts.Contains(ScratchPad));
		TestTrue(TEXT("The call still calls it, under the same name"), Caller->FunctionScript == ScratchPad && ScratchPad->GetFName() == Name);
		UObject* Owner = nullptr;
		FGuid OwnerEmitterId;
		TestTrue(TEXT("It is found as the emitter's"), FindScratchPadList(*System, *ScratchPad, Owner, OwnerEmitterId) == &EmitterScratchPads->Scripts && Owner == EmitterScratchPads && OwnerEmitterId == EmitterId);
		if (TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1))
		{
			TestEqual(TEXT("Titled as a move"), Transactions->GetUndoTitle(0).ToString(), FString(TEXT("Move scratch pad script")));
		}

		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestTrue(TEXT("Undo gives it back to the system"), System->ScratchPadScripts.Contains(ScratchPad) && ScratchPad->GetOuter() == System.Get() && !EmitterScratchPads->Scripts.Contains(ScratchPad));
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestTrue(TEXT("Redo gives it to the emitter"), EmitterScratchPads->Scripts.Contains(ScratchPad) && ScratchPad->GetOuter() == EmitterScratchPads);

		MoveScratchPad(*System, *ScratchPad, FNiagaraEmitterHandle());
		TestTrue(TEXT("Moved back, the system lists and owns it"), System->ScratchPadScripts.Contains(ScratchPad) && ScratchPad->GetOuter() == System.Get() && !EmitterScratchPads->Scripts.Contains(ScratchPad));
		TestTrue(TEXT("And the call still calls it"), Caller->FunctionScript == ScratchPad);
	});

	It("Refuses to move a scratch pad to an emitter while the system's own stack calls it", [this]()
	{
		UNiagaraNodeOutput* SystemOutput = FNiagaraEditorTestUtilities::FindTestOutputNode(*System, FGuid(), ENiagaraScriptUsage::SystemUpdateScript);
		UNiagaraNodeFunctionCall* SystemCaller = SystemOutput != nullptr ? FNiagaraEditorTestUtilities::AddTestModule(*SystemOutput, *ScratchPad) : nullptr;
		if (!TestNotNull(TEXT("The system stack calls the scratch pad"), SystemCaller))
		{
			return;
		}
		Transactions->Reset();
		FText Reason;
		TestFalse(TEXT("The emitter cannot take it"), CanMoveScratchPad(*System, *ScratchPad, GetEmitterHandle(), Reason));
		TestFalse(TEXT("Saying why"), Reason.IsEmpty());
		MoveScratchPad(*System, *ScratchPad, GetEmitterHandle());
		TestTrue(TEXT("It stays the system's"), System->ScratchPadScripts.Contains(ScratchPad) && ScratchPad->GetOuter() == System.Get());
		TestEqual(TEXT("No transaction is recorded"), Transactions->GetQueueLength(), 0);
	});

	It("The scratch pad panel lists an emitter's scratch pads, which only that emitter's stacks can call", [this]()
	{
		const FNiagaraEmitterHandle* Handle = System->GetEmitterHandles().FindByPredicate([this](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == EmitterId; });
		UNiagaraEmitter* Emitter = Handle != nullptr ? Handle->GetInstance().Emitter.Get() : nullptr;
		if (!TestNotNull(TEXT("The scratch pad is called"), Caller) || !TestNotNull(TEXT("The system has the emitter"), Emitter))
		{
			return;
		}
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Options.MessageLogGuid = FGuid::NewGuid();
		TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(*System, Options);
		UNiagaraScratchPadViewModel* Panel = Model->GetScriptScratchPadViewModel();
		const TSharedPtr<FNiagaraScratchPadScriptViewModel> ScriptViewModel = Panel->GetViewModelForScript(ScratchPad);
		if (!TestTrue(TEXT("The panel lists the system's scratch pad"), ScriptViewModel.IsValid()))
		{
			Model->Cleanup();
			return;
		}
		TestTrue(TEXT("Which every stack can call"), Panel->GetOwningEmitter(ScratchPad) == nullptr && Panel->CanStackCallScript(ScratchPad, nullptr) && Panel->CanStackCallScript(ScratchPad, Emitter));
		TestTrue(TEXT("The emitter is offered as an owner"), Panel->GetOwningEmitterChoices().Contains(Emitter) && Panel->CanEmitterOwnScripts(Emitter) && !Panel->CanEmitterOwnScripts(nullptr));

		Panel->SetActiveScriptViewModel(ScriptViewModel.ToSharedRef());
		Transactions->Reset();
		Panel->MoveActiveScript(Emitter);
		TestTrue(TEXT("Moved, the panel still lists it, with the same view model"), Panel->GetViewModelForScript(ScratchPad) == ScriptViewModel);
		TestTrue(TEXT("As the emitter's"), Panel->GetOwningEmitter(ScratchPad) == Emitter);
		TestTrue(TEXT("Only the emitter's stacks can call it"), Panel->CanStackCallScript(ScratchPad, Emitter) && !Panel->CanStackCallScript(ScratchPad, nullptr));
		TestEqual(TEXT("The move is one transaction"), Transactions->GetQueueLength(), 1);

		const int32 NumSystemScratchPads = System->ScratchPadScripts.Num();
		TestTrue(TEXT("Pasted to one of the emitter's stacks, it is called as it is"), Panel->GetOrCreateScriptForPaste(ScratchPad, Emitter) == ScratchPad);
		UNiagaraScript* SystemCopy = Panel->GetOrCreateScriptForPaste(ScratchPad, nullptr);
		TestTrue(TEXT("Pasted to the system's stack, the system gets a copy to call"), SystemCopy != nullptr && SystemCopy != ScratchPad && System->ScratchPadScripts.Num() == NumSystemScratchPads + 1 && System->ScratchPadScripts.Contains(SystemCopy));

		TSharedPtr<FNiagaraScratchPadScriptViewModel> Created = Panel->CreateNewScript(ENiagaraScriptUsage::Module, ENiagaraScriptUsage::ParticleUpdateScript, FNiagaraTypeDefinition(), Emitter);
		TestTrue(TEXT("A scratch pad created for the emitter is the emitter's"), Created.IsValid() && Panel->GetOwningEmitter(Created->GetOriginalScript()) == Emitter);

		UEdGraph* Graph = Caller->GetGraph();
		Panel->SetActiveScriptViewModel(ScriptViewModel.ToSharedRef());
		Panel->DeleteActiveScript();
		TestTrue(TEXT("The panel deletes the emitter's scratch pad and the module calling it"), !Panel->GetViewModelForScript(ScratchPad).IsValid() && !Graph->Nodes.Contains(Caller));
		Model->Cleanup();
	});

	It("Copying an emitter copies its scratch pads along with it, for the copy's stacks to call", [this]()
	{
		if (!TestNotNull(TEXT("The scratch pad is called"), Caller))
		{
			return;
		}
		MoveScratchPad(*System, *ScratchPad, GetEmitterHandle());
		const FEmitterHandleCopySource CopySource{ System.Get(), EmitterId };
		const TArray<FGuid> CopyIds = CopyEmitterHandles(MakeArrayView(&CopySource, 1), *System);
		const FNiagaraEmitterHandle* Copy = CopyIds.Num() == 1 ? System->GetEmitterHandles().FindByPredicate([&CopyIds](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == CopyIds[0]; }) : nullptr;
		FVersionedNiagaraEmitterData* CopyData = Copy != nullptr ? Copy->GetEmitterData() : nullptr;
		UNiagaraScratchPadContainer* CopyScratchPads = CopyData != nullptr ? CopyData->ScratchPads.Get() : nullptr;
		if (!TestNotNull(TEXT("The emitter is copied, with a scratch pad list"), CopyScratchPads))
		{
			return;
		}
		UNiagaraScript* CopiedScratchPad = CopyScratchPads->Scripts.Num() == 1 ? CopyScratchPads->Scripts[0].Get() : nullptr;
		if (!TestNotNull(TEXT("The copy has one scratch pad"), CopiedScratchPad))
		{
			return;
		}
		TestTrue(TEXT("Of its own"), CopiedScratchPad != ScratchPad && CopiedScratchPad->GetOuter() == CopyScratchPads);
		TArray<UNiagaraNodeFunctionCall*> CopyCalls;
		if (UNiagaraScriptSource* CopyGraphSource = Cast<UNiagaraScriptSource>(CopyData->GraphSource))
		{
			CopyGraphSource->NodeGraph->GetNodesOfClass(CopyCalls);
		}
		TestTrue(TEXT("Which the copy's stack calls"), CopyCalls.ContainsByPredicate([CopiedScratchPad](const UNiagaraNodeFunctionCall* Call) { return Call->FunctionScript == CopiedScratchPad; }));
		TestFalse(TEXT("Rather than the source emitter's"), CopyCalls.ContainsByPredicate([this](const UNiagaraNodeFunctionCall* Call) { return Call->FunctionScript == ScratchPad; }));
		TestEqual(TEXT("The system gains no scratch pad"), System->ScratchPadScripts.Num(), 0);
		TestTrue(TEXT("The source emitter keeps its own"), Caller->FunctionScript == ScratchPad);
	});

	It("The scratch pad panel lists the scratch pads an emitter inherits from its parent, read only", [this]()
	{
		UNiagaraEmitter* Parent = FNiagaraEditorTestUtilities::CreateEmptyTestEmitter();
		FVersionedNiagaraEmitterData* ParentData = Parent != nullptr ? Parent->GetLatestEmitterData() : nullptr;
		UNiagaraScratchPadContainer* ParentScratchPads = ParentData != nullptr ? ParentData->ScratchPads.Get() : nullptr;
		if (!TestNotNull(TEXT("The parent emitter has a scratch pad list"), ParentScratchPads))
		{
			return;
		}
		AddScratchPad(*ParentScratchPads, ParentScratchPads->Scripts, *Source, TEXT("InheritedScratchPad"), false, false);
		const FGuid ChildId = System->AddEmitterHandle(*Parent, TEXT("Child"), Parent->GetExposedVersion().VersionGuid).GetId();
		const FNiagaraEmitterHandle* Child = System->GetEmitterHandles().FindByPredicate([&ChildId](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == ChildId; });
		FVersionedNiagaraEmitterData* ChildData = Child != nullptr ? Child->GetEmitterData() : nullptr;
		UNiagaraScratchPadContainer* InheritedScratchPads = ChildData != nullptr ? ChildData->ParentScratchPads.Get() : nullptr;
		UNiagaraScript* Inherited = InheritedScratchPads != nullptr && InheritedScratchPads->Scripts.Num() == 1 ? InheritedScratchPads->Scripts[0].Get() : nullptr;
		if (!TestNotNull(TEXT("The child emitter has its copy of the parent's scratch pad"), Inherited))
		{
			return;
		}
		UNiagaraEmitter* ChildEmitter = Child->GetInstance().Emitter.Get();

		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Options.MessageLogGuid = FGuid::NewGuid();
		TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(*System, Options);
		UNiagaraScratchPadViewModel* Panel = Model->GetScriptScratchPadViewModel();
		const TSharedRef<FNiagaraScratchPadScriptViewModel>* Listed = Panel->GetScriptViewModels().FindByPredicate([Inherited](const TSharedRef<FNiagaraScratchPadScriptViewModel>& Candidate) { return Candidate->GetOriginalScript() == Inherited; });
		if (!TestNotNull(TEXT("The panel lists the inherited script"), Listed))
		{
			Model->Cleanup();
			return;
		}
		TestTrue(TEXT("As inherited, under the child emitter"), Panel->IsInheritedScript(Inherited) && Panel->GetOwningEmitter(Inherited) == ChildEmitter);
		TestFalse(TEXT("The system's own scratch pad is not inherited"), Panel->IsInheritedScript(ScratchPad));
		TestFalse(TEXT("It is not found as a scratch pad of this system, so its callers stay inherited modules"), Panel->GetViewModelForScript(Inherited).IsValid());
		TestFalse(TEXT("No stack can add it"), Panel->CanStackCallScript(Inherited, ChildEmitter) || Panel->CanStackCallScript(Inherited, nullptr));
		TestTrue(TEXT("The child can still own scratch pads"), Panel->CanEmitterOwnScripts(ChildEmitter));

		Panel->SetActiveScriptViewModel(*Listed);
		FText Reason;
		TestFalse(TEXT("It can not be moved"), Panel->CanMoveActiveScript(nullptr, Reason));
		Panel->DeleteActiveScript();
		TestTrue(TEXT("Nor deleted"), InheritedScratchPads->Scripts.Contains(Inherited) && Panel->IsInheritedScript(Inherited));

		TSharedPtr<FNiagaraScratchPadScriptViewModel> Created = Panel->CreateNewScript(ENiagaraScriptUsage::Module, ENiagaraScriptUsage::ParticleUpdateScript, FNiagaraTypeDefinition(), ChildEmitter);
		TestTrue(TEXT("A scratch pad created for the child is its own, not inherited"), Created.IsValid() && Panel->GetOwningEmitter(Created->GetOriginalScript()) == ChildEmitter && !Panel->IsInheritedScript(Created->GetOriginalScript()) && ChildData->ScratchPads->Scripts.Contains(Created->GetOriginalScript()));
		Model->Cleanup();
	});

	for (bool bShouldTransact : { true, false })
	{
		It(bShouldTransact ? "Scratch pad edits join an outer transaction" : "Opted out scratch pad edits record in an outer transaction", [this, bShouldTransact]()
		{
			if (!TestNotNull(TEXT("The scratch pad is called"), Caller))
			{
				return;
			}
			{
				const FScopedTransaction Outer(NSLOCTEXT("NiagaraScratchPadAssetOperationsTests", "Outer", "Edit scratch pads"));
				UNiagaraScript* Added = AddScratchPad(*System, System->ScratchPadScripts, *Source, TEXT("Added"), false, bShouldTransact);
				if (TestNotNull(TEXT("Adding succeeds"), Added))
				{
					RemoveScratchPad(*System, System->ScratchPadScripts, *Added, bShouldTransact);
				}
				RefreshScriptCallers(*ScratchPad, TEXT("Scratch pad test"), bShouldTransact);
				RemoveScratchPadAndCallers(*System, *System, System->ScratchPadScripts, *ScratchPad, bShouldTransact);
			}
			if (TestEqual(TEXT("All of it is the outer transaction"), Transactions->GetQueueLength(), 1))
			{
				TestEqual(TEXT("Which is the caller's"), Transactions->GetUndoTitle(0).ToString(), FString(TEXT("Edit scratch pads")));
			}
			TestTrue(TEXT("Undo"), Transactions->Undo());
			TestTrue(TEXT("Undo restores the scratch pad and the module calling it"), System->ScratchPadScripts.Contains(ScratchPad) && Caller->GetGraph()->Nodes.Contains(Caller) && Caller->FunctionScript == ScratchPad);
			TestEqual(TEXT("And leaves only it listed"), System->ScratchPadScripts.Num(), 1);
			TestTrue(TEXT("Redo"), Transactions->Redo());
			TestFalse(TEXT("Redo removes it again"), System->ScratchPadScripts.Contains(ScratchPad));
		});
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
