// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraScratchPadAssetOperations.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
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
