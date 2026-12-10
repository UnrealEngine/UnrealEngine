// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraEventHandlerAssetOperations.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraEmitterViewModel.h"
#include "ViewModels/NiagaraScriptViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackEventScriptItemGroup.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackObject.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

BEGIN_DEFINE_SPEC(FNiagaraEventHandlerAssetOperationsSpec, "Niagara.Editor.AssetOperations.EventHandlers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
	TStrongObjectPtr<UNiagaraEmitter> BaseEmitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TSharedPtr<FNiagaraSystemViewModel> Model;
	FTSTicker::FDelegateHandle AssertionTickerHandle;
	FVersionedNiagaraEmitter Emitter;
	FGuid EmitterId;
	FGuid InheritedUsageId;
	UNiagaraGraph* Graph = nullptr;

	UNiagaraScript* FindScript(FGuid UsageId) const;
	void CreateModel();
	void VerifyGraphUndoRedo(UNiagaraScript& Script, FName ParameterName);
	TArray<FGuid> GetStackHandlers() const;
END_DEFINE_SPEC(FNiagaraEventHandlerAssetOperationsSpec)

UNiagaraScript* FNiagaraEventHandlerAssetOperationsSpec::FindScript(FGuid UsageId) const
{
	const FNiagaraEventScriptProperties* Handler = Emitter.GetEmitterData()->GetEventHandlers().FindByPredicate([UsageId](const FNiagaraEventScriptProperties& Candidate)
	{
		return Candidate.Script != nullptr && Candidate.Script->GetUsageId() == UsageId;
	});
	return Handler ? Handler->Script.Get() : nullptr;
}

void FNiagaraEventHandlerAssetOperationsSpec::CreateModel()
{
	FNiagaraSystemViewModelOptions Options;
	Options.bCanAutoCompile = false;
	Options.bCanSimulate = false;
	Options.bCompileForEdit = false;
	Model = MakeShared<FNiagaraSystemViewModel>();
	Model->Initialize(*System, Options);
}

TArray<FGuid> FNiagaraEventHandlerAssetOperationsSpec::GetStackHandlers() const
{
	TArray<UNiagaraStackEventScriptItemGroup*> Groups;
	Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Groups, true);
	TArray<FGuid> Result;
	for (const UNiagaraStackEventScriptItemGroup* Group : Groups)
	{
		Result.Add(Group->GetScriptUsageId());
	}

	return Result;
}

void FNiagaraEventHandlerAssetOperationsSpec::VerifyGraphUndoRedo(UNiagaraScript& Script, FName ParameterName)
{
	UNiagaraGraph* EditedGraph = CastChecked<UNiagaraScriptSource>(Script.GetLatestSource())->NodeGraph;
	UNiagaraNodeOutput* Output = EditedGraph->FindOutputNode(Script.GetUsage(), Script.GetUsageId());
	if (!TestNotNull(TEXT("Output to edit"), Output))
	{
		return;
	}

	System->RequestCompile(false);
	System->WaitForCompilationComplete(false, false);
	const FNiagaraVMExecutableDataId Before = Script.GetVMExecutableDataCompilationId();
	TArray<UNiagaraNode*> BeforeTraversal;
	EditedGraph->BuildTraversal(BeforeTraversal, Script.GetUsage(), Script.GetUsageId());
	{
		const FScopedTransaction Transaction(NSLOCTEXT("NiagaraEventHandlerTests", "GraphEdit", "Edit script graph"));
		EditedGraph->Modify();
		FNiagaraStackGraphUtilities::AddParameterModuleToStack({FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), ParameterName)}, *Output, INDEX_NONE, {TEXT("1.0")});
	}

	System->RequestCompile(false);
	System->WaitForCompilationComplete(false, false);
	const FNiagaraVMExecutableDataId After = Script.GetVMExecutableDataCompilationId();
	TestTrue(TEXT("The graph edit changes compiled code"), After != Before);
	TestTrue(TEXT("Undo graph edit"), GEditor->UndoTransaction());
	System->WaitForCompilationComplete(false, false);
	TArray<UNiagaraNode*> RestoredTraversal;
	EditedGraph->BuildTraversal(RestoredTraversal, Script.GetUsage(), Script.GetUsageId());
	TestTrue(TEXT("Undo restores the original connected graph"), RestoredTraversal == BeforeTraversal);
	FNiagaraVMExecutableDataId RestoredSource;
	Script.ComputeVMCompilationId(RestoredSource, FGuid(), nullptr);
	TestTrue(TEXT("Undo compiles the restored source without an emitter property transaction"), Script.GetVMExecutableDataCompilationId() == RestoredSource);
	TestTrue(TEXT("Undo discards the edited graph's compiled code"), Script.GetVMExecutableDataCompilationId() != After);
	TestTrue(TEXT("Redo graph edit"), GEditor->RedoTransaction());
	System->WaitForCompilationComplete(false, false);
	TestTrue(TEXT("Redo recompiles edited graph"), Script.GetVMExecutableDataCompilationId() == After);
}

void FNiagaraEventHandlerAssetOperationsSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;

	BeforeEach([this]()
	{
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
		BaseEmitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		FNiagaraEventScriptProperties Properties;
		Properties.SpawnNumber = 1;
		UNiagaraScript* BaseScript = CreateEventHandler(FNiagaraEmitterHandle(*BaseEmitter, BaseEmitter->GetExposedVersion().VersionGuid), Properties).GetScript();
		if (TestNotNull(TEXT("Create the inherited handler"), BaseScript))
		{
			InheritedUsageId = BaseScript->GetUsageId();
		}

		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		EmitterId = System->GetEmitterHandles()[0].GetId();
		Emitter = System->GetEmitterHandles()[0].GetInstance();
		Graph = CastChecked<UNiagaraScriptSource>(Emitter.GetEmitterData()->GraphSource)->NodeGraph;
		Transactions->Reset();
	});

	AfterEach([this]()
	{
		FTSTicker::RemoveTicker(AssertionTickerHandle);
		AssertionTickerHandle.Reset();
		if (Model)
		{
			Model->Cleanup();
			Model.Reset();
		}

		System->KillAllActiveCompilations();
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		Transactions.Reset();
		System.Reset();
		BaseEmitter.Reset();
		Emitter = FVersionedNiagaraEmitter();
		Graph = nullptr;
	});

	It("creates a configured script and graph and restores both through undo and redo", [this]()
	{
		FNiagaraEventScriptProperties Properties;
		Properties.ExecutionMode = EScriptExecutionMode::SpawnedParticles;
		Properties.SpawnNumber = 2;
		Properties.SourceEventName = "Collision";
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0], Properties);
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Created handler script"), Script))
		{
			return;
		}

		const FGuid UsageId = Script->GetUsageId();
		TestTrue(TEXT("The script resolves its owning version"), Script->GetOuterEmitter() == Emitter);
		TestNotNull(TEXT("The handler has a graph output"), Graph->FindOutputNode(ENiagaraScriptUsage::ParticleEventScript, UsageId));
		TestEqual(TEXT("Initial settings reach the handler"), Handler.GetProperties()->SpawnNumber, 2u);
		TestTrue(TEXT("Undo add"), GEditor->UndoTransaction());
		TestNull(TEXT("Undo removes the handler"), FindScript(UsageId));
		TestNull(TEXT("Undo removes the graph output"), Graph->FindOutputNode(ENiagaraScriptUsage::ParticleEventScript, UsageId));
		TestTrue(TEXT("Redo add"), GEditor->RedoTransaction());
		TestNotNull(TEXT("Redo restores the handler"), FindScript(UsageId));
		TestNotNull(TEXT("Redo restores the output"), Graph->FindOutputNode(ENiagaraScriptUsage::ParticleEventScript, UsageId));
	});

	It("removes only the selected handler and its modules and supports undo and redo", [this]()
	{
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0]);
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Created handler"), Script))
		{
			return;
		}

		const FGuid UsageId = Script->GetUsageId();
		UNiagaraNodeOutput* Output = Graph->FindOutputNode(ENiagaraScriptUsage::ParticleEventScript, UsageId);
		if (!TestNotNull(TEXT("Handler output"), Output))
		{
			return;
		}

		UNiagaraNodeAssignment* Module = FNiagaraStackGraphUtilities::AddParameterModuleToStack({FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), "Particles.EventValue")}, *Output, INDEX_NONE, {TEXT("1.0")});
		TestTrue(TEXT("Remove local handler"), RemoveEventHandler(Handler));
		TestFalse(TEXT("Removed script is no longer a handler"), Handler.GetProperties().IsValid());
		TestNull(TEXT("Output removed"), Graph->FindOutputNode(ENiagaraScriptUsage::ParticleEventScript, UsageId));
		TestFalse(TEXT("Owned module removed"), Graph->Nodes.Contains(Module));
		TestNotNull(TEXT("Sibling handler survives"), FindScript(InheritedUsageId));
		TestTrue(TEXT("Undo removal"), GEditor->UndoTransaction());
		TestNotNull(TEXT("Handler restored"), FindScript(UsageId));
		TestTrue(TEXT("Module restored"), Graph->Nodes.Contains(Module));
		TestTrue(TEXT("Redo removal"), GEditor->RedoTransaction());
		TestNull(TEXT("Handler removed again"), FindScript(UsageId));
	});

	It("retains handler identity across sibling edits removal undo and redo", [this]()
	{
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0]);
		if (!TestTrue(TEXT("Created handler is valid"), Handler.IsValid()))
		{
			return;
		}

		UNiagaraScript* Script = Handler.GetScript();
		const FNiagaraEventHandlerHandle Sibling = CreateEventHandler(System->GetEmitterHandles()[0]);
		TestTrue(TEXT("Discovery returns the same handler identity"), System->GetEmitterHandles()[0].GetEventHandlers().Contains(Handler));
		TestTrue(TEXT("Remove sibling"), RemoveEventHandler(Sibling));
		TestEqual(TEXT("Sibling edits preserve the selected script"), Handler.GetScript(), Script);
		TestTrue(TEXT("Remove selected handler"), RemoveEventHandler(Handler));
		TestFalse(TEXT("Retained handle no longer resolves"), Handler.IsValid());
		TestFalse(TEXT("Different removed handlers retain distinct identities"), Handler == Sibling);
		TestFalse(TEXT("Removed handle cannot read properties"), Handler.GetProperties().IsValid());
		TestFalse(TEXT("Removed handle cannot edit properties"), SetEventHandlerProperties(Handler, FNiagaraEventScriptProperties()));
		TestTrue(TEXT("Undo selected removal"), GEditor->UndoTransaction());
		TestEqual(TEXT("Retained handle resolves the restored script"), Handler.GetScript(), Script);
		TestTrue(TEXT("Restored discovery preserves identity"), System->GetEmitterHandles()[0].GetEventHandlers().Contains(Handler));
		TestFalse(TEXT("Sibling remains removed"), Sibling.IsValid());
		TestTrue(TEXT("Redo selected removal"), GEditor->RedoTransaction());
		TestFalse(TEXT("Redo invalidates the retained handle again"), Handler.IsValid());
	});

	It("resolves a replacement script through the same handler identity and undo redo", [this]()
	{
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0]);
		UNiagaraScript* OriginalScript = Handler.GetScript();
		if (!TestNotNull(TEXT("Created handler"), OriginalScript))
		{
			return;
		}

		UNiagaraScript* ReplacementScript = DuplicateObject<UNiagaraScript>(OriginalScript, Emitter.Emitter, MakeUniqueObjectName(Emitter.Emitter, UNiagaraScript::StaticClass(), "ReplacementEventScript"));
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraEventHandlerTests", "ReplaceHandlerScript", "Replace handler script"));
			Emitter.Emitter->Modify();
			Emitter.GetEmitterData()->GetEventHandlerByIdUnsafe(OriginalScript->GetUsageId())->Script = ReplacementScript;
		}

		TestTrue(TEXT("Replacement is a different script object"), ReplacementScript != OriginalScript);
		TestEqual(TEXT("Retained handle resolves the replacement"), Handler.GetScript(), ReplacementScript);
		TestTrue(TEXT("Replacement preserves logical identity"), Handler == FNiagaraEventHandlerHandle(*ReplacementScript));
		TestTrue(TEXT("Discovery preserves the retained identity"), System->GetEmitterHandles()[0].GetEventHandlers().Contains(Handler));
		TestTrue(TEXT("Undo replacement"), GEditor->UndoTransaction());
		TestEqual(TEXT("The same handle resolves the original after undo"), Handler.GetScript(), OriginalScript);
		TestTrue(TEXT("Redo replacement"), GEditor->RedoTransaction());
		if (!TestEqual(TEXT("The same handle resolves the replacement after redo"), Handler.GetScript(), ReplacementScript))
		{
			return;
		}

		FNiagaraEventScriptProperties Properties = Handler.GetProperties().Get();
		Properties.SpawnNumber = 8;
		TestTrue(TEXT("Existing handle edits the replacement handler"), SetEventHandlerProperties(Handler, Properties));
		TestEqual(TEXT("Replacement receives the settings"), FNiagaraEventHandlerHandle(*ReplacementScript).GetProperties()->SpawnNumber, 8u);
	});

	It("distinguishes matching usage IDs in different emitters and versions", [this]()
	{
		BaseEmitter->EnableVersioning();
		const FGuid OriginalVersion = BaseEmitter->GetExposedVersion().VersionGuid;
		const FGuid OtherVersion = BaseEmitter->AddNewVersion(1, 1);
		const FVersionedNiagaraEmitterData* ParentData = BaseEmitter->GetEmitterData(OriginalVersion);
		const FVersionedNiagaraEmitterData* OtherVersionData = BaseEmitter->GetEmitterData(OtherVersion);
		if (!TestNotNull(TEXT("Original version exists"), ParentData) || !TestNotNull(TEXT("Copied version exists"), OtherVersionData))
		{
			return;
		}

		if (!TestEqual(TEXT("Original version contains its handler"), ParentData->GetEventHandlers().Num(), 1) || !TestEqual(TEXT("Copied version contains its handler"), OtherVersionData->GetEventHandlers().Num(), 1))
		{
			return;
		}

		UNiagaraScript* ParentScript = ParentData->GetEventHandlers()[0].Script;
		UNiagaraScript* OtherVersionScript = OtherVersionData->GetEventHandlers()[0].Script;
		UNiagaraScript* ChildScript = FindScript(InheritedUsageId);
		if (!TestNotNull(TEXT("Original handler script"), ParentScript) || !TestNotNull(TEXT("Copied handler script"), OtherVersionScript) || !TestNotNull(TEXT("Inherited handler"), ChildScript))
		{
			return;
		}

		const FNiagaraEventHandlerHandle ParentHandler(*ParentScript);
		const FNiagaraEventHandlerHandle OtherVersionHandler(*OtherVersionScript);
		const FNiagaraEventHandlerHandle ChildHandler(*ChildScript);
		if (!TestTrue(TEXT("Original handler resolves"), ParentHandler.IsValid()) || !TestTrue(TEXT("Copied handler resolves"), OtherVersionHandler.IsValid()) || !TestTrue(TEXT("Inherited handler resolves"), ChildHandler.IsValid()))
		{
			return;
		}

		TestEqual(TEXT("Inherited copy shares the usage ID"), ChildScript->GetUsageId(), ParentScript->GetUsageId());
		TestEqual(TEXT("Version copy shares the usage ID"), OtherVersionScript->GetUsageId(), ParentScript->GetUsageId());
		TestFalse(TEXT("Emitter ownership distinguishes inherited handlers"), ParentHandler == ChildHandler);
		TestFalse(TEXT("Version distinguishes handlers within one emitter"), ParentHandler == OtherVersionHandler);
		FNiagaraEventScriptProperties Properties = OtherVersionHandler.GetProperties().Get();
		Properties.SpawnNumber = 9;
		TestTrue(TEXT("Edit the selected version"), SetEventHandlerProperties(OtherVersionHandler, Properties));
		TestEqual(TEXT("Selected version changes"), OtherVersionHandler.GetProperties()->SpawnNumber, 9u);
		TestEqual(TEXT("Original version stays unchanged"), ParentHandler.GetProperties()->SpawnNumber, 1u);
		TestEqual(TEXT("Inherited copy stays unchanged"), ChildHandler.GetProperties()->SpawnNumber, 1u);
		BaseEmitter->DeleteVersion(OtherVersion);
		TestFalse(TEXT("Deleted version invalidates its handle"), OtherVersionHandler.IsValid());
		TestTrue(TEXT("Original version remains available"), ParentHandler.IsValid());
		BaseEmitter->DisableVersioning(OriginalVersion);
		TestFalse(TEXT("An old version handle cannot fall back to unversioned data"), OtherVersionHandler.IsValid());
	});

	It("edits authored settings without replacing script or generated dataset data", [this]()
	{
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0]);
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Created handler"), Script))
		{
			return;
		}

		const FNiagaraEventScriptProperties Before = Handler.GetProperties().Get();
		FNiagaraEventScriptProperties Properties = Before;
		Properties.Script = Emitter.GetEmitterData()->SpawnScriptProps.Script;
		Properties.EventReceivers.Emplace("UnexpectedReceiver", NAME_None, NAME_None);
		Properties.EventGenerators.AddDefaulted();
		Properties.SpawnNumber = 8;
		Properties.MaxEventsPerFrame = 11;
		TestTrue(TEXT("Set authored settings"), SetEventHandlerProperties(Handler, Properties));
		const TConstStructView<FNiagaraEventScriptProperties> Changed = Handler.GetProperties();
		TestEqual(TEXT("Script identity preserved"), Changed->Script.Get(), Script);
		TestEqual(TEXT("Receiver cache preserved"), Changed->EventReceivers.Num(), Before.EventReceivers.Num());
		TestEqual(TEXT("Generator cache preserved"), Changed->EventGenerators.Num(), Before.EventGenerators.Num());
		TestEqual(TEXT("Spawn count changed"), Changed->SpawnNumber, 8u);
		TestTrue(TEXT("Undo settings"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the old value"), Handler.GetProperties()->SpawnNumber, Before.SpawnNumber);
		TestTrue(TEXT("Redo settings"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo restores the new value"), Handler.GetProperties()->MaxEventsPerFrame, 11u);
	});

	It("compiles native creation execution mode and initial value edits without an editor model", [this]()
	{
		FNiagaraEventScriptProperties Properties;
		Properties.ExecutionMode = EScriptExecutionMode::EveryParticle;
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0], Properties);
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Created handler"), Script))
		{
			return;
		}

		System->WaitForCompilationComplete(false, false);
		TestTrue(TEXT("Native creation compiles the new script"), Script->AreScriptAndSourceSynchronized());
		TestFalse(TEXT("Every-particle bytecode has no event-spawn define"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnDefine));
		Properties.ExecutionMode = EScriptExecutionMode::SpawnedParticles;
		TestTrue(TEXT("Change execution mode"), SetEventHandlerProperties(Handler, Properties));
		System->WaitForCompilationComplete(false, false);
		TestTrue(TEXT("Compiled bytecode uses event spawning"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnDefine));
		TestTrue(TEXT("Compiled bytecode writes initial attributes"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnInitialAttribWritesDefine));
		Properties.UpdateAttributeInitialValues = false;
		TestTrue(TEXT("Disable initial attribute writes"), SetEventHandlerProperties(Handler, Properties));
		System->WaitForCompilationComplete(false, false);
		TestFalse(TEXT("Compiled bytecode stops writing initial attributes"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnInitialAttribWritesDefine));
		TestTrue(TEXT("Undo initial attribute edit"), GEditor->UndoTransaction());
		System->WaitForCompilationComplete(false, false);
		TestTrue(TEXT("Undo recompiles initial attribute writes"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnInitialAttribWritesDefine));
		TestTrue(TEXT("Undo execution mode edit"), GEditor->UndoTransaction());
		System->WaitForCompilationComplete(false, false);
		TestFalse(TEXT("Undo recompiles every-particle execution"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnDefine));
		TestTrue(TEXT("Redo execution mode edit"), GEditor->RedoTransaction());
		System->WaitForCompilationComplete(false, false);
		TestTrue(TEXT("Redo recompiles event spawning"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnDefine));
		TestTrue(TEXT("Redo initial attribute edit"), GEditor->RedoTransaction());
		System->WaitForCompilationComplete(false, false);
		TestFalse(TEXT("Redo recompiles without initial attribute writes"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnInitialAttribWritesDefine));
	});

	It("recovers compiled handler settings with an open editor and leaves unrelated systems alone", [this]()
	{
		CreateModel();
		TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		OtherSystem->RequestCompile(false);
		OtherSystem->WaitForCompilationComplete(false, false);
		const TSharedPtr<const FNiagaraScriptRuntimeData> OtherRuntime = OtherSystem->GetScriptRuntimeData(nullptr, *OtherSystem->GetSystemSpawnScript());
		if (!TestTrue(TEXT("Unrelated system has compiled runtime data"), OtherRuntime.IsValid()))
		{
			return;
		}

		UNiagaraScript* Script = FindScript(InheritedUsageId);
		if (!TestNotNull(TEXT("Inherited handler"), Script))
		{
			return;
		}

		const FNiagaraEventHandlerHandle Handler(*Script);

		FNiagaraEventScriptProperties Properties = Handler.GetProperties().Get();
		Properties.ExecutionMode = EScriptExecutionMode::SpawnedParticles;
		TestTrue(TEXT("Change handler execution mode"), SetEventHandlerProperties(Handler, Properties));
		System->WaitForCompilationComplete(false, false);
		TestTrue(TEXT("Changed mode is compiled"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnDefine));
		TestTrue(TEXT("Undo with an editor model"), GEditor->UndoTransaction());
		System->WaitForCompilationComplete(false, false);
		TestFalse(TEXT("Restored mode is compiled"), Script->GetVMExecutableDataCompilationId().AdditionalDefines.Contains(FNiagaraCompileOptions::EventSpawnDefine));
		TestTrue(TEXT("Rebuilt editor retains the handler"), GetStackHandlers().Contains(InheritedUsageId));
		Model->DeleteEmitters({EmitterId});
		TestEqual(TEXT("Editor operation removes the emitter"), System->GetNumEmitters(), 0);
		TestTrue(TEXT("Undo editor deletion before a view-model tick"), GEditor->UndoTransaction());
		System->WaitForCompilationComplete(false, false);
		TestEqual(TEXT("Undo restores the emitter"), System->GetNumEmitters(), 1);
		TestTrue(TEXT("Rebuilt editor restores the handler"), GetStackHandlers().Contains(InheritedUsageId));
		TestTrue(TEXT("Unrelated runtime data is unchanged"), OtherSystem->GetScriptRuntimeData(nullptr, *OtherSystem->GetSystemSpawnScript()) == OtherRuntime);
	});

	It("recovers a system graph edit without an editor model", [this]()
	{
		VerifyGraphUndoRedo(*System->GetSystemSpawnScript(), "System.UndoValue");
	});

	It("notifies listeners when initialization compiles a synchronized system", [this]()
	{
		System->RequestCompile(false);
		System->WaitForCompilationComplete(false, false);
		Model = MakeShared<FNiagaraSystemViewModel>();
		bool bNotified = false;
		const FDelegateHandle Handle = Model->OnSystemCompiled().AddLambda([&bNotified]()
		{
			bNotified = true;
		});
		ON_SCOPE_EXIT
		{
			Model->OnSystemCompiled().Remove(Handle);
		};
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = System->GetCompileForEdit();
		Model->Initialize(*System, Options);
		TestTrue(TEXT("Synchronous initialization compilation notifies registered listeners"), bNotified);
	});

	It("notifies the editor when undo recompiles a system with no emitters", [this]()
	{
		System->RemoveEmitterHandle(System->GetEmitterHandle(0));
		FNiagaraStackGraphUtilities::RebuildEmitterNodes(*System);
		CreateModel();
		System->WaitForCompilationComplete(false, false);
		UNiagaraScript* Script = System->GetSystemSpawnScript();
		UNiagaraGraph* SystemGraph = CastChecked<UNiagaraScriptSource>(Script->GetLatestSource())->NodeGraph;
		UNiagaraNodeOutput* Output = SystemGraph->FindOutputNode(Script->GetUsage(), Script->GetUsageId());
		if (!TestNotNull(TEXT("System output"), Output))
		{
			return;
		}

		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraEventHandlerTests", "EmptySystemGraphEdit", "Edit system graph"));
			FNiagaraStackGraphUtilities::AddParameterModuleToStack({FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), "System.CompileNotification")}, *Output, INDEX_NONE, {TEXT("1.0")});
		}

		System->RequestCompile(false);
		System->WaitForCompilationComplete(false, false);
		bool bNotified = false;
		const FDelegateHandle Handle = Model->OnSystemCompiled().AddLambda([&bNotified]()
		{
			bNotified = true;
		});
		ON_SCOPE_EXIT
		{
			Model->OnSystemCompiled().Remove(Handle);
		};
		TestTrue(TEXT("Undo the system graph edit"), GEditor->UndoTransaction());
		System->WaitForCompilationComplete(false, false);
		TestTrue(TEXT("System-only undo notifies editor subscribers"), bNotified);
	});

	LatentIt("includes subsequent graph edits in a queued emitter compilation", [this](const FDoneDelegate& Done)
	{
		CreateModel();
		const TSharedPtr<FNiagaraEmitterHandleViewModel> Added = Model->AddEmitter(FVersionedNiagaraEmitter(BaseEmitter.Get(), BaseEmitter->GetExposedVersion().VersionGuid));
		if (!TestTrue(TEXT("Add an emitter through the editor adapter"), Added.IsValid()))
		{
			Done.Execute();
			return;
		}

		UNiagaraScript* Script = Added->GetEmitterViewModel()->GetEmitter().GetEmitterData()->SpawnScriptProps.Script;
		UNiagaraGraph* AddedGraph = CastChecked<UNiagaraScriptSource>(Script->GetLatestSource())->NodeGraph;
		UNiagaraNodeOutput* Output = AddedGraph->FindEquivalentOutputNode(Script->GetUsage(), Script->GetUsageId());
		if (!TestNotNull(TEXT("Added emitter's particle spawn output"), Output))
		{
			Done.Execute();
			return;
		}

		FNiagaraStackGraphUtilities::AddParameterModuleToStack({FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), "Particles.QueuedCompile")}, *Output, INDEX_NONE, {TEXT("1.0")});
		AssertionTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, Script, Done](float DeltaTime)
		{
			System->PollForCompilationComplete();
			if (System->HasOutstandingCompilationRequests() || !Script->AreScriptAndSourceSynchronized())
			{
				return true;
			}

			TestTrue(TEXT("Queued compilation produces executable code for the later edit"), Script->GetVMExecutableDataCompilationId().IsValid());
			Done.Execute();
			return false;
		}));
	});

	It("recovers an event graph edit without an emitter property transaction", [this]()
	{
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0]);
		UNiagaraScript* Script = Handler.GetScript();
		if (TestNotNull(TEXT("Local handler"), Script))
		{
			VerifyGraphUndoRedo(*Script, "Particles.UndoValue");
		}
	});

	It("rejects invalid execution modes without modifying the emitter", [this]()
	{
		UNiagaraScript* Script = FindScript(InheritedUsageId);
		if (!TestNotNull(TEXT("Inherited handler"), Script))
		{
			return;
		}

		const FNiagaraEventHandlerHandle Handler(*Script);

		const FNiagaraEventScriptProperties Before = Handler.GetProperties().Get();
		FNiagaraEventScriptProperties Properties = Before;
		Properties.ExecutionMode = static_cast<EScriptExecutionMode>(StaticEnum<EScriptExecutionMode>()->GetMaxEnumValue());
		TestFalse(TEXT("Sentinel cannot create a handler"), CreateEventHandler(System->GetEmitterHandles()[0], Properties).IsValid());
		TestFalse(TEXT("Sentinel cannot configure a handler"), SetEventHandlerProperties(Handler, Properties));
		TestEqual(TEXT("The handler list is unchanged"), Emitter.GetEmitterData()->GetEventHandlers().Num(), 1);
		TestTrue(TEXT("The execution mode is unchanged"), Handler.GetProperties()->ExecutionMode == Before.ExecutionMode);
	});

	It("rejects invalid emitter handles and scripts outside the event handler list", [this]()
	{
		TestFalse(TEXT("An empty emitter handle cannot create a handler"), CreateEventHandler(FNiagaraEmitterHandle()).IsValid());
		UNiagaraStatelessEmitter* StatelessEmitter = NewObject<UNiagaraStatelessEmitter>(System.Get());
		TestFalse(TEXT("A stateless emitter cannot create a handler"), CreateEventHandler(FNiagaraEmitterHandle(*StatelessEmitter)).IsValid());
		TestEqual(TEXT("Refused creation preserves the standard emitter's handlers"), Emitter.GetEmitterData()->GetEventHandlers().Num(), 1);

		const FGuid UsageId = FGuid::NewGuid();
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0], FNiagaraEventScriptProperties(), true, UsageId);
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Created handler"), Script))
		{
			return;
		}
		TestEqual(TEXT("Keyed by the usage id given"), Script->GetUsageId(), UsageId);
		TestFalse(TEXT("The same usage id again is refused"), CreateEventHandler(System->GetEmitterHandles()[0], FNiagaraEventScriptProperties(), true, UsageId).IsValid());

		TestTrue(TEXT("Remove handler"), RemoveEventHandler(Handler));
		FNiagaraEventScriptProperties Properties;
		Properties.SpawnNumber = 99;
		TestFalse(TEXT("Removed script cannot be configured"), SetEventHandlerProperties(Handler, Properties));
		TestFalse(TEXT("Removed script cannot be removed twice"), RemoveEventHandler(Handler));
		TestFalse(TEXT("Removed script cannot produce a new valid handle"), FNiagaraEventHandlerHandle(*Script).IsValid());
		TestFalse(TEXT("Spawn script cannot produce an event handler handle"), FNiagaraEventHandlerHandle(*Emitter.GetEmitterData()->SpawnScriptProps.Script).IsValid());
		TestFalse(TEXT("Spawn script cannot be removed as a handler"), RemoveEventHandler(FNiagaraEventHandlerHandle(*Emitter.GetEmitterData()->SpawnScriptProps.Script)));
		TestNotNull(TEXT("Inherited handler remains"), FindScript(InheritedUsageId));
		TestNotNull(TEXT("Particle spawn output remains"), Graph->FindOutputNode(ENiagaraScriptUsage::ParticleSpawnScript));
	});

	It("allows inherited settings overrides and reset but refuses inherited deletion", [this]()
	{
		UNiagaraScript* Script = FindScript(InheritedUsageId);
		if (!TestNotNull(TEXT("Inherited handler"), Script))
		{
			return;
		}

		const FNiagaraEventHandlerHandle Handler(*Script);

		FNiagaraEventScriptProperties Properties = Handler.GetProperties().Get();
		Properties.SpawnNumber = 7;
		Properties.UpdateAttributeInitialValues = false;
		TestTrue(TEXT("Handler is inherited"), IsEventHandlerInherited(Handler));
		TestFalse(TEXT("Inherited handler cannot be deleted"), RemoveEventHandler(Handler));
		TestTrue(TEXT("Inherited settings can be overridden"), SetEventHandlerProperties(Handler, Properties));
		TestTrue(TEXT("Reset handler"), ResetEventHandlerToBase(Handler));
		TestEqual(TEXT("Parent spawn count restored"), Handler.GetProperties()->SpawnNumber, 1u);
		TestTrue(TEXT("Parent initial-value setting restored"), Handler.GetProperties()->UpdateAttributeInitialValues);
		TestTrue(TEXT("Undo reset"), GEditor->UndoTransaction());
		TestEqual(TEXT("Override restored"), Handler.GetProperties()->SpawnNumber, 7u);
		TestFalse(TEXT("Initial-value override restored"), Handler.GetProperties()->UpdateAttributeInitialValues);
	});

	It("updates source execution order before notifying and resets it to the parent", [this]()
	{
		const FNiagaraEmitterHandle Producer = System->AddEmitterHandle(*BaseEmitter, "Producer", BaseEmitter->GetExposedVersion().VersionGuid);
		UNiagaraScript* Script = FindScript(InheritedUsageId);
		if (!TestNotNull(TEXT("Inherited consumer handler"), Script))
		{
			return;
		}

		const FNiagaraEventHandlerHandle Handler(*Script);

		FNiagaraEventScriptProperties Properties = Handler.GetProperties().Get();
		Properties.SourceEmitterID = Producer.GetId();
		Properties.SourceEventName = "Collision";
		bool bObservedProducerFirst = false;
		const FDelegateHandle Handle = Emitter.Emitter->OnPropertiesChanged().AddLambda([this, &bObservedProducerFirst]()
		{
			const TConstArrayView<FNiagaraEmitterExecutionIndex> Order = System->GetEmitterExecutionOrder();
			bObservedProducerFirst = Order.Num() == 2 && Order[0].EmitterIndex == 1;
		});
		ON_SCOPE_EXIT
		{
			Emitter.Emitter->OnPropertiesChanged().Remove(Handle);
		};
		TestTrue(TEXT("Configure event source"), SetEventHandlerProperties(Handler, Properties));
		TestTrue(TEXT("Observers see the producer before its consumer"), bObservedProducerFirst);
		TestTrue(TEXT("Reset source to parent"), ResetEventHandlerToBase(Handler));
		TestFalse(TEXT("Self source restored"), Handler.GetProperties()->SourceEmitterID.IsValid());
		const TConstArrayView<FNiagaraEmitterExecutionIndex> Order = System->GetEmitterExecutionOrder();
		if (TestEqual(TEXT("Both emitters remain in execution order"), Order.Num(), 2))
		{
			TestEqual(TEXT("Source dependency was removed"), Order[0].EmitterIndex, 0);
		}

		TestTrue(TEXT("Undo source reset"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the producer dependency"), System->GetEmitterExecutionOrder()[0].EmitterIndex, 1);
		TestTrue(TEXT("Redo source reset"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo removes the producer dependency"), System->GetEmitterExecutionOrder()[0].EmitterIndex, 0);
	});

	It("merges a UI field edit with newer API settings and leaves other handlers alone", [this]()
	{
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0]);
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Created handler"), Script))
		{
			return;
		}

		TStrongObjectPtr<UNiagaraStackEventWrapper> Wrapper(NewObject<UNiagaraStackEventWrapper>(GetTransientPackage(), NAME_None, RF_Transactional));
		Wrapper->Initialize(Emitter.ToWeakPtr(), Script->GetUsageId());
		FNiagaraEventScriptProperties Properties = Handler.GetProperties().Get();
		Properties.MaxEventsPerFrame = 6;
		TestTrue(TEXT("API changes an independent setting"), SetEventHandlerProperties(Handler, Properties));
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraEventHandlerTests", "PanelEdit", "Edit handler spawn count"));
			Wrapper->Modify();
			Wrapper->EventHandlerScriptProps[0].SpawnNumber = 9;
			FPropertyChangedEvent Change(FNiagaraEventScriptProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FNiagaraEventScriptProperties, SpawnNumber)), EPropertyChangeType::ValueSet);
			Wrapper->PostEditChangeProperty(Change);
		}

		TestEqual(TEXT("UI field is committed"), Handler.GetProperties()->SpawnNumber, 9u);
		TestEqual(TEXT("Newer API field survives"), Handler.GetProperties()->MaxEventsPerFrame, 6u);
		TestEqual(TEXT("Sibling handler is untouched"), FNiagaraEventHandlerHandle(*FindScript(InheritedUsageId)).GetProperties()->SpawnNumber, 1u);
		TestTrue(TEXT("Undo UI edit"), GEditor->UndoTransaction());
		TestEqual(TEXT("UI edit undone"), Handler.GetProperties()->SpawnNumber, 0u);
		TestEqual(TEXT("Earlier API edit survives undo"), Handler.GetProperties()->MaxEventsPerFrame, 6u);
		TestTrue(TEXT("Redo UI edit"), GEditor->RedoTransaction());
		TestEqual(TEXT("UI edit restored"), Handler.GetProperties()->SpawnNumber, 9u);
	});

	It("keeps an existing editor model current after view-model creation and native settings and removal", [this]()
	{
		CreateModel();
		FNiagaraEventScriptProperties InitialProperties;
		InitialProperties.SpawnNumber = 3;
		InitialProperties.SourceEventName = "Collision";
		const FNiagaraEventHandlerHandle Handler = Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterViewModel()->CreateEventHandler(InitialProperties);
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Created handler"), Script))
		{
			return;
		}

		TestEqual(TEXT("View-model creation uses initial settings"), Handler.GetProperties()->SpawnNumber, 3u);
		TestEqual(TEXT("View-model creation uses the source event"), Handler.GetProperties()->SourceEventName, FName("Collision"));
		const FGuid UsageId = Script->GetUsageId();
		TestTrue(TEXT("Stack receives the new handler"), GetStackHandlers().Contains(UsageId));
		TArray<UNiagaraStackEventHandlerPropertiesItem*> Items;
		Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Items, true);
		UNiagaraStackEventWrapper* Wrapper = nullptr;
		for (UNiagaraStackEventHandlerPropertiesItem* Item : Items)
		{
			if (Item->GetEventScriptUsageId() == UsageId)
			{
				TArray<UNiagaraStackObject*> Objects;
				Item->GetUnfilteredChildrenOfType(Objects);
				Wrapper = Objects.Num() == 1 ? Cast<UNiagaraStackEventWrapper>(Objects[0]->GetObject()) : nullptr;
			}
		}

		if (!TestNotNull(TEXT("Existing details draft"), Wrapper))
		{
			return;
		}

		FNiagaraEventScriptProperties Properties = Handler.GetProperties().Get();
		Properties.SpawnNumber = 4;
		TestTrue(TEXT("Native settings edit"), SetEventHandlerProperties(Handler, Properties));
		TestEqual(TEXT("Existing details draft sees the edit"), Wrapper->EventHandlerScriptProps[0].SpawnNumber, 4u);
		TestTrue(TEXT("Native removal"), RemoveEventHandler(Handler));
		TestFalse(TEXT("Stack drops the removed handler"), GetStackHandlers().Contains(UsageId));
		TestTrue(TEXT("Stack retains the inherited handler"), GetStackHandlers().Contains(InheritedUsageId));
	});

	It("edits the requested standalone emitter version", [this]()
	{
		BaseEmitter->EnableVersioning();
		const FGuid OriginalVersion = BaseEmitter->GetExposedVersion().VersionGuid;
		const FGuid OtherVersion = BaseEmitter->AddNewVersion(1, 1);
		const FVersionedNiagaraEmitter Other(BaseEmitter.Get(), OtherVersion);
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(FNiagaraEmitterHandle(Other));
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Handler in another version"), Script))
		{
			return;
		}

		TestTrue(TEXT("Script resolves the correct version"), Script->GetOuterEmitter() == Other);
		TestEqual(TEXT("Original version retains its one handler"), BaseEmitter->GetEmitterData(OriginalVersion)->GetEventHandlers().Num(), 1);
		FNiagaraEventScriptProperties Properties = Handler.GetProperties().Get();
		Properties.SpawnNumber = 12;
		TestTrue(TEXT("Configure selected version"), SetEventHandlerProperties(Handler, Properties));
		TestEqual(TEXT("Selected version changed"), Handler.GetProperties()->SpawnNumber, 12u);
		TestEqual(TEXT("Original version settings unchanged"), BaseEmitter->GetEmitterData(OriginalVersion)->GetEventHandlers()[0].SpawnNumber, 1u);
	});

	It("refreshes copied versioned emitters through native add and remove", [this]()
	{
		BaseEmitter->EnableVersioning();
		EmitterId = FNiagaraEditorUtilities::AddEmitterToSystem(*System, *BaseEmitter, BaseEmitter->GetExposedVersion().VersionGuid);
		const FNiagaraEmitterHandle* CopiedHandle = System->GetEmitterHandles().FindByPredicate([this](const FNiagaraEmitterHandle& Handle)
		{
			return Handle.GetId() == EmitterId;
		});
		if (!TestNotNull(TEXT("Copied emitter handle"), CopiedHandle))
		{
			return;
		}

		Emitter = CopiedHandle->GetInstance();
		CreateModel();
		const FVersionedNiagaraEmitter ResolvedEmitter(Emitter.Emitter, Emitter.Emitter->GetExposedVersion().VersionGuid);
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(FNiagaraEmitterHandle(ResolvedEmitter));
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Add to resolved non-versioned data"), Script))
		{
			return;
		}

		const FGuid UsageId = Script->GetUsageId();
		const TSharedRef<FNiagaraScriptViewModel> ScriptModel = Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterViewModel()->GetSharedScriptViewModel();
		TestTrue(TEXT("Stack receives copied emitter handler"), GetStackHandlers().Contains(UsageId));
		TestTrue(TEXT("Script model includes the new handler"), ScriptModel->GetScripts().ContainsByPredicate([Script](const FVersionedNiagaraScriptWeakPtr& Candidate)
		{
			return Candidate.Script == Script;
		}));
		TestTrue(TEXT("Remove copied emitter handler"), RemoveEventHandler(Handler));
		TestFalse(TEXT("Stack removes copied emitter handler"), GetStackHandlers().Contains(UsageId));
		TestFalse(TEXT("Script model removes the handler"), ScriptModel->GetScripts().ContainsByPredicate([Script](const FVersionedNiagaraScriptWeakPtr& Candidate)
		{
			return Candidate.Script == Script;
		}));
	});

	It("preserves handler identity settings and graph through save and reload", [this]()
	{
		FNiagaraEventScriptProperties Properties;
		Properties.SourceEventName = "Collision";
		Properties.SpawnNumber = 3;
		const FNiagaraEventHandlerHandle Handler = CreateEventHandler(System->GetEmitterHandles()[0], Properties);
		UNiagaraScript* Script = Handler.GetScript();
		if (!TestNotNull(TEXT("Created handler"), Script))
		{
			return;
		}

		const FGuid UsageId = Script->GetUsageId();
		System->KillAllActiveCompilations();
		const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString MountPoint = TEXT("/EventHandlerTest_") + Suffix + TEXT("/");
		const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("EventHandlers") / Suffix) + TEXT("/");
		const FString Filename = Directory + TEXT("EventSystem.uasset");
		IFileManager::Get().MakeDirectory(*Directory, true);
		FPackageName::RegisterMountPoint(MountPoint, Directory);
		ON_SCOPE_EXIT
		{
			FPackageName::UnRegisterMountPoint(MountPoint, Directory);
			IFileManager::Get().Delete(*Filename);
			IFileManager::Get().DeleteDirectory(*Directory);
		};
		TStrongObjectPtr<UPackage> Package(CreatePackage(*(MountPoint + TEXT("EventSystem"))));
		TStrongObjectPtr<UNiagaraSystem> SavedSystem(DuplicateObject<UNiagaraSystem>(System.Get(), Package.Get(), TEXT("EventSystem")));
		SavedSystem->GetEmitterHandle(0).GetEmitterData()->RemoveParent();
		TArray<UObject*> Objects;
		GetObjectsWithOuter(Package.Get(), Objects, EGetObjectsFlags::IncludeNestedObjects);
		for (UObject* Object : Objects)
		{
			Object->ClearFlags(RF_Transient);
		}

		SavedSystem->SetFlags(RF_Public);
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public;
		SaveArgs.SaveFlags = SAVE_NoError;
		SaveArgs.bSlowTask = false;
		if (!TestTrue(TEXT("Save fixture"), UPackage::SavePackage(Package.Get(), SavedSystem.Get(), *Filename, SaveArgs)))
		{
			return;
		}

		Package->Rename(*(TEXT("/Temp/EventHandlerSaved_") + Suffix), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
		TStrongObjectPtr<UPackage> LoadedPackage(LoadPackage(nullptr, *Filename, LOAD_None));
		UNiagaraSystem* LoadedSystem = LoadedPackage ? FindObject<UNiagaraSystem>(LoadedPackage.Get(), TEXT("EventSystem")) : nullptr;
		ON_SCOPE_EXIT
		{
			if (LoadedSystem != nullptr)
			{
				LoadedSystem->KillAllActiveCompilations();
			}

			if (LoadedPackage)
			{
				ResetLoaders(LoadedPackage.Get());
			}
		};
		if (!TestNotNull(TEXT("Reload fixture"), LoadedSystem))
		{
			return;
		}

		TestTrue(TEXT("Reloaded a new object"), LoadedSystem != SavedSystem.Get());
		FVersionedNiagaraEmitterData* LoadedData = LoadedSystem->GetEmitterHandle(0).GetEmitterData();
		FNiagaraEventScriptProperties* LoadedHandler = LoadedData->GetEventHandlerByIdUnsafe(UsageId);
		if (TestNotNull(TEXT("Reacquire handler by persistent usage identity"), LoadedHandler))
		{
			TestEqual(TEXT("Settings survive"), LoadedHandler->SpawnNumber, 3u);
			TestEqual(TEXT("Source event survives"), LoadedHandler->SourceEventName, FName("Collision"));
			UNiagaraGraph* LoadedGraph = CastChecked<UNiagaraScriptSource>(LoadedData->GraphSource)->NodeGraph;
			TestNotNull(TEXT("Event output survives"), LoadedGraph->FindOutputNode(ENiagaraScriptUsage::ParticleEventScript, UsageId));
		}
	});
}

#endif
