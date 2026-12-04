// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "AssetOperations/NiagaraGraphAssetOperations.h"
#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "AssetOperations/NiagaraParameterBindingAssetOperations.h"
#include "AssetOperations/NiagaraScratchPadAssetOperations.h"
#include "AssetOperations/NiagaraScriptAssetOperations.h"
#include "AssetOperations/NiagaraSimulationStageAssetOperations.h"
#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "EdGraphSchema_Niagara.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Misc/ScopeExit.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScratchPadContainer.h"
#include "NiagaraScript.h"
#include "NiagaraScriptRuntimeData.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"
#include "UpgradeNiagaraScriptResults.h"
#include "ViewModels/NiagaraCurveSelectionViewModel.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraParameterPanelViewModel.h"
#include "Toolkits/SystemToolkitModes/NiagaraSystemToolkitModeBase.h"
#include "ViewModels/NiagaraScratchPadScriptViewModel.h"
#include "ViewModels/NiagaraScratchPadViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackFunctionInput.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
#include "ViewModels/Stack/NiagaraStackScriptItemGroup.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

namespace NiagaraModuleAssetOperationsTests
{

UNiagaraNodeAssignment* AddAssignment(UNiagaraNodeOutput& Output, FName Name)
{
	return FNiagaraStackGraphUtilities::AddParameterModuleToStack(
		{FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), Name)}, Output, INDEX_NONE, {TEXT("0.0")});
}

UNiagaraNodeInput* AddCurveInput(UNiagaraNodeFunctionCall& Module, FName Name)
{
	const FNiagaraParameterHandle Handle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(
		FNiagaraParameterHandle::CreateModuleParameterHandle(Name), &Module);
	UEdGraphPin& Pin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(
		Module, Handle, FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FGuid(), FGuid());
	UNiagaraDataInterface* DataInterface = nullptr;
	FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(
		Pin, UNiagaraDataInterfaceCurve::StaticClass(), Name.ToString(), DataInterface);
	return CastChecked<UNiagaraNodeInput>(DataInterface->GetOuter());
}

}

BEGIN_DEFINE_SPEC(FNiagaraModuleAssetOperationsSpec, "Niagara.Editor.AssetOperations.Modules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> BaseEmitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TSharedPtr<FNiagaraSystemViewModel> Model;
	UNiagaraGraph* Graph = nullptr;
	UNiagaraNodeOutput* Output = nullptr;
	UNiagaraNodeAssignment* Module = nullptr;
	UNiagaraNodeAssignment* PreviousModule = nullptr;
	UNiagaraNodeAssignment* NextModule = nullptr;
	FGuid InheritedModuleId;
	FGuid EmitterId;
	FDelegateHandle EnabledDelegateHandle;
	FDelegateHandle RemovedDelegateHandle;
	int32 GlobalEnabledNotifications = 0;
	int32 GlobalRemovalNotifications = 0;
	bool bNotificationInsideTransaction = false;
	TArray<UObject*> RemovedModuleDataInterfaces;
	UNiagaraSpriteRendererProperties* Sprite = nullptr;
	UNiagaraNodeOutput* UpdateOutput = nullptr;
	FNiagaraVariable RemovalColor;

	const FNiagaraEmitterHandle& EmitterHandle() const { return System->GetEmitterHandles()[0]; }
	void CreateModel(bool bReadOnly = false, bool bProcessingOnly = false);
	UNiagaraStackModuleItem* FindModuleItem(FGuid Id, bool bSystemStack = false);
	TArray<FGuid> GetModuleOrder();
END_DEFINE_SPEC(FNiagaraModuleAssetOperationsSpec)

void FNiagaraModuleAssetOperationsSpec::CreateModel(bool bReadOnly, bool bProcessingOnly)
{
	const FGuid ModuleId = Module->NodeGuid;
	const FGuid PreviousId = PreviousModule->NodeGuid;
	const FGuid NextId = NextModule->NodeGuid;
	FNiagaraSystemViewModelOptions Options;
	Options.bCanAutoCompile = false;
	Options.bCanSimulate = false;
	Options.bCompileForEdit = false;
	Options.MessageLogGuid = FGuid::NewGuid();
	Options.bIsReadOnly = bReadOnly;
	Options.bIsForDataProcessingOnly = bProcessingOnly;
	Model = MakeShared<FNiagaraSystemViewModel>();
	Model->Initialize(*System, Options);
	Graph = CastChecked<UNiagaraScriptSource>(System->GetEmitterHandles()[0].GetEmitterData()->GraphSource)->NodeGraph;
	Output = Graph->FindOutputNode(ENiagaraScriptUsage::EmitterSpawnScript);
	Module = CastChecked<UNiagaraNodeAssignment>(&FindModuleItem(ModuleId)->GetModuleNode());
	PreviousModule = CastChecked<UNiagaraNodeAssignment>(&FindModuleItem(PreviousId)->GetModuleNode());
	NextModule = CastChecked<UNiagaraNodeAssignment>(&FindModuleItem(NextId)->GetModuleNode());
}

UNiagaraStackModuleItem* FNiagaraModuleAssetOperationsSpec::FindModuleItem(FGuid Id, bool bSystemStack)
{
	UNiagaraStackViewModel* Stack = bSystemStack ? Model->GetSystemStackViewModel()
		: Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel();
	TArray<UNiagaraStackModuleItem*> Items;
	Stack->GetRootEntry()->GetUnfilteredChildrenOfType(Items, true);
	for (UNiagaraStackModuleItem* Item : Items)
	{
		if (Item->GetModuleNode().NodeGuid == Id)
		{
			return Item;
		}
	}
	AddError(TEXT("Expected module was not found in the stack"));
	return nullptr;
}

TArray<FGuid> FNiagaraModuleAssetOperationsSpec::GetModuleOrder()
{
	TArray<UNiagaraNodeFunctionCall*> Modules;
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Output, Modules);
	TArray<FGuid> Result;
	for (UNiagaraNodeFunctionCall* Node : Modules)
	{
		Result.Add(Node->NodeGuid);
	}
	return Result;
}

void FNiagaraModuleAssetOperationsSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;
	using namespace NiagaraModuleAssetOperationsTests;

	BeforeEach([this]()
	{
		// These tests require a disposable editor session because they clear its undo history.
		GEditor->Trans->Reset(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "Setup", "Module asset operations test setup"));
		BaseEmitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		UNiagaraGraph* BaseGraph = CastChecked<UNiagaraScriptSource>(BaseEmitter->GetLatestEmitterData()->GraphSource)->NodeGraph;
		UNiagaraNodeOutput* BaseOutput = BaseGraph->FindOutputNode(ENiagaraScriptUsage::EmitterSpawnScript);
		InheritedModuleId = AddAssignment(*BaseOutput, "Emitter.InheritedValue")->NodeGuid;
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		const FNiagaraEmitterHandle& EmitterHandle = System->GetEmitterHandles()[0];
		EmitterId = EmitterHandle.GetId();
		Graph = CastChecked<UNiagaraScriptSource>(EmitterHandle.GetEmitterData()->GraphSource)->NodeGraph;
		Output = Graph->FindOutputNode(ENiagaraScriptUsage::EmitterSpawnScript);
		PreviousModule = AddAssignment(*Output, "Emitter.BeforeValue");
		Module = AddAssignment(*Output, "Emitter.ModuleValue");
		NextModule = AddAssignment(*Output, "Emitter.AfterValue");
		GlobalEnabledNotifications = 0;
		GlobalRemovalNotifications = 0;
		bNotificationInsideTransaction = false;
		EnabledDelegateHandle = OnModuleEnabledChanged().AddLambda([this](UNiagaraNodeFunctionCall& ChangedModule)
		{
			++GlobalEnabledNotifications;
			bNotificationInsideTransaction = GEditor->IsTransactionActive();
		});
		RemovedDelegateHandle = OnModuleRemoved().AddLambda(
			[this](UNiagaraSystem& OwningSystem, UNiagaraNodeFunctionCall& RemovedModule, const TArray<UObject*>& RemovedObjects)
		{
			++GlobalRemovalNotifications;
			bNotificationInsideTransaction = GEditor->IsTransactionActive();
			TestTrue(TEXT("Removal identifies its system"), &OwningSystem == System.Get());
			TestTrue(TEXT("Removal identifies its module"), &RemovedModule == Module);
			RemovedModuleDataInterfaces = RemovedObjects;
		});
	});

	AfterEach([this]()
	{
		OnModuleEnabledChanged().Remove(EnabledDelegateHandle);
		OnModuleRemoved().Remove(RemovedDelegateHandle);
		RemovedModuleDataInterfaces.Reset();
		if (Model)
		{
			Model->Cleanup();
			Model.Reset();
		}
		System->KillAllActiveCompilations();
		// The shared merge cache must not retain keys for transient fixture emitters after teardown.
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		System.Reset();
		BaseEmitter.Reset();
		GEditor->Trans->Reset(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "Teardown", "Module asset operations test teardown"));
	});

	It("Native enable affects the whole module group and remains undoable", [this]()
	{
		UNiagaraNodeInput* Input = AddCurveInput(*Module, "Curve");
		UNiagaraNodeParameterMapSet* Overrides = FNiagaraStackGraphUtilities::GetStackFunctionOverrideNode(*Module);
		SetModuleEnabled(*Module, false);
		for (UNiagaraNode* Node : TArray<UNiagaraNode*>{Module, Overrides, Input})
		{
			TestEqual(TEXT("Every module node is disabled"), Node->GetDesiredEnabledState(), ENodeEnabledState::Disabled);
		}
		TestEqual(TEXT("Neighbor remains enabled"), NextModule->GetDesiredEnabledState(), ENodeEnabledState::Enabled);
		TestEqual(TEXT("Native enable broadcasts once"), GlobalEnabledNotifications, 1);
		TestTrue(TEXT("Enable broadcasts within its transaction"), bNotificationInsideTransaction);
		TestTrue(TEXT("Undo enable succeeds"), GEditor->UndoTransaction());
		for (UNiagaraNode* Node : TArray<UNiagaraNode*>{Module, Overrides, Input})
		{
			TestEqual(TEXT("Undo restores every module node"), Node->GetDesiredEnabledState(), ENodeEnabledState::Enabled);
		}
		TestTrue(TEXT("Redo enable succeeds"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo disables the input"), Input->GetDesiredEnabledState(), ENodeEnabledState::Disabled);

		int32 RecompileNotifications = 0;
		const FDelegateHandle Handle = UE::Niagara::AssetOperations::OnGraphChanged().AddLambda([this, &RecompileNotifications](const UNiagaraGraph& ChangedGraph, const FEdGraphEditAction& InAction)
		{
			if (&ChangedGraph == Graph && (InAction.Action & GRAPHACTION_GenericNeedsRecompile) != 0)
			{
				++RecompileNotifications;
			}
		});
		SetModuleEnabled(*Module, false);
		UE::Niagara::AssetOperations::OnGraphChanged().Remove(Handle);
		TestEqual(TEXT("Same-value enable still notifies"), RecompileNotifications, 1);
		TestEqual(TEXT("Repeated setter also publishes its operation"), GlobalEnabledNotifications, 2);
		SetModuleEnabled(*Module, true);
		for (UNiagaraNode* Node : TArray<UNiagaraNode*>{Module, Overrides, Input})
		{
			TestEqual(TEXT("Native enable restores every module node"), Node->GetDesiredEnabledState(), ENodeEnabledState::Enabled);
		}
	});

	It("Native removal preserves neighbors and restores graph and rapid iteration state through undo redo", [this]()
	{
		UNiagaraNodeInput* ParameterInput = AddCurveInput(*Module, "ParameterCurve");
		UNiagaraNodeInput* AttributeInput = AddCurveInput(*Module, "AttributeCurve");
		AttributeInput->Usage = ENiagaraInputNodeUsage::Attribute;
		UNiagaraNodeInput* UnrelatedInput = AddCurveInput(*PreviousModule, "UnrelatedCurve");
		const TArray<FGuid> InitialOrder = GetModuleOrder();
		TArray<FGuid> RemovedOrder = InitialOrder;
		RemovedOrder.Remove(Module->NodeGuid);
		const FVersionedNiagaraEmitter Emitter = System->GetEmitterHandles()[0].GetInstance();
		UNiagaraScript* Script = Emitter.GetEmitterData()->EmitterSpawnScriptProps.Script;
		const FNiagaraVariable RapidParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(
			Emitter.Emitter->GetUniqueEmitterName(), Script->GetUsage(),
			FName(*(Module->GetFunctionName() + TEXT(".ModuleValue"))), FNiagaraTypeDefinition::GetFloatDef());
		Script->RapidIterationParameters.SetParameterValue<float>(17.5f, RapidParameter, true);
		FNiagaraStackGraphUtilities::CleanUpStaleRapidIterationParameters(*Script, Emitter);
		TestTrue(TEXT("Rapid parameter belongs to the existing module"), Script->RapidIterationParameters.IndexOf(RapidParameter) != INDEX_NONE);

		TestTrue(TEXT("Native removal succeeds"), RemoveModule(*System, EmitterHandle(), *Module));
		TestTrue(TEXT("Stack reconnects its neighbors"), GetModuleOrder() == RemovedOrder);
		TestFalse(TEXT("Module is removed from the graph"), Graph->Nodes.Contains(Module));
		TestFalse(TEXT("Parameter input is removed"), Graph->Nodes.Contains(ParameterInput));
		TestFalse(TEXT("Attribute input is removed"), Graph->Nodes.Contains(AttributeInput));
		TestTrue(TEXT("Unrelated input is preserved"), Graph->Nodes.Contains(UnrelatedInput));
		TestTrue(TEXT("Only parameter DIs are reported"), RemovedModuleDataInterfaces == TArray<UObject*>{ParameterInput->GetDataInterface()});
		FNiagaraStackGraphUtilities::CleanUpStaleRapidIterationParameters(*Script, Emitter);
		TestEqual(TEXT("Stale rapid parameter is cleaned up"), Script->RapidIterationParameters.IndexOf(RapidParameter), INDEX_NONE);
		TestEqual(TEXT("Native removal broadcasts once"), GlobalRemovalNotifications, 1);
		TestTrue(TEXT("Removal broadcasts within its transaction"), bNotificationInsideTransaction);

		TestTrue(TEXT("Undo removal succeeds"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores stack order"), GetModuleOrder() == InitialOrder);
		TestTrue(TEXT("Undo restores the input node"), Graph->Nodes.Contains(ParameterInput));
		TestEqual(TEXT("Undo restores owning-script rapid iteration value"),
			Script->RapidIterationParameters.GetParameterValue<float>(RapidParameter), 17.5f);
		TestTrue(TEXT("Redo removal succeeds"), GEditor->RedoTransaction());
		TestTrue(TEXT("Redo restores the remaining stack"), GetModuleOrder() == RemovedOrder);
		TestEqual(TEXT("Redo restores cleaned script state"), Script->RapidIterationParameters.IndexOf(RapidParameter), INDEX_NONE);
	});

	for (bool bShouldTransact : {true, false})
	{
		It(bShouldTransact ? "Native operations join an outer transaction" : "Opted out native operations record in an outer transaction",
			[this, bShouldTransact]()
		{
			const TArray<FGuid> InitialOrder = GetModuleOrder();
			{
				const FScopedTransaction Outer(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "GroupedEdits", "Edit modules"));
				SetModuleEnabled(*PreviousModule, false, bShouldTransact);
				TestTrue(TEXT("Grouped removal succeeds"), RemoveModule(*System, EmitterHandle(), *Module, bShouldTransact));
			}
			TestTrue(TEXT("Undo grouped edits succeeds"), GEditor->UndoTransaction());
			TestTrue(TEXT("Undo restores module order"), GetModuleOrder() == InitialOrder);
			TestEqual(TEXT("Undo restores enabled state"), PreviousModule->GetDesiredEnabledState(), ENodeEnabledState::Enabled);
			TestTrue(TEXT("Redo grouped edits succeeds"), GEditor->RedoTransaction());
			TestFalse(TEXT("Redo removes module"), Graph->Nodes.Contains(Module));
			TestEqual(TEXT("Redo restores disabled state"), PreviousModule->GetDesiredEnabledState(), ENodeEnabledState::Disabled);
		});
	}

	It("Processing views track system handles across undo and redo", [this]()
	{
		CreateModel(false, true);
		TFunction<bool()> HandlesAreLive = [this]()
		{
			const TArray<FNiagaraEmitterHandle>& Handles = System->GetEmitterHandles();
			for (const TSharedRef<FNiagaraEmitterHandleViewModel>& HandleViewModel : Model->GetEmitterHandleViewModels())
			{
				const FNiagaraEmitterHandle* Handle = HandleViewModel->GetEmitterHandle();
				if (!Handles.ContainsByPredicate([Handle](const FNiagaraEmitterHandle& LiveHandle) { return &LiveHandle == Handle; }))
				{
					return false;
				}
			}
			return Model->GetEmitterHandleViewModels().Num() == Handles.Num();
		};
		{
			// Same shape as the external edit utilities' module removal; undo reallocates the system's handle array.
			const FScopedTransaction Outer(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "SystemRemoval", "Remove module with system"));
			System->Modify();
			TestTrue(TEXT("Removal inside a system transaction succeeds"), RemoveModule(*System, EmitterHandle(), *Module, false));
		}
		TestTrue(TEXT("Undo system removal succeeds"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo leaves handle views on the live handles"), HandlesAreLive());
		TestTrue(TEXT("Redo system removal succeeds"), GEditor->RedoTransaction());
		TestTrue(TEXT("Redo leaves handle views on the live handles"), HandlesAreLive());
		Model->GetCurveSelectionViewModel()->Refresh();
		Model->Tick(0.0f);
	});
	for (bool bProcessingOnly : {false, true})
	{
		It(bProcessingOnly ? "Processing views retain non inherited eligibility" : "Normal views retain inherited local and system eligibility",
			[this, bProcessingOnly]()
		{
			UNiagaraGraph* SystemGraph = CastChecked<UNiagaraScriptSource>(System->GetSystemSpawnScript()->GetLatestSource())->NodeGraph;
			UNiagaraNodeOutput* SystemOutput = SystemGraph->FindOutputNode(ENiagaraScriptUsage::SystemSpawnScript);
			UNiagaraNodeAssignment* SystemModule = AddAssignment(*SystemOutput, "System.ModuleValue");
			CreateModel(false, bProcessingOnly);
			UNiagaraStackModuleItem* Inherited = FindModuleItem(InheritedModuleId);
			UNiagaraStackModuleItem* Local = FindModuleItem(Module->NodeGuid);
			UNiagaraStackModuleItem* SystemItem = FindModuleItem(SystemModule->NodeGuid, true);
			if (!Inherited || !Local || !SystemItem)
			{
				return;
			}
			const FVersionedNiagaraEmitter Parent(BaseEmitter.Get(), BaseEmitter->GetExposedVersion().VersionGuid);
			const FVersionedNiagaraEmitter Context = bProcessingOnly ? FVersionedNiagaraEmitter() : Parent;
			TestFalse(TEXT("Native parent context identifies inherited module"), CanMoveAndDeleteModule(Inherited->GetModuleNode(), *Output, Parent));
			TestEqual(TEXT("Caller selects the expected inherited eligibility"), Inherited->CanMoveAndDelete(), bProcessingOnly);
			TestEqual(TEXT("Native predicate agrees with selected context"),
				CanMoveAndDeleteModule(Inherited->GetModuleNode(), *Output, Context), Inherited->CanMoveAndDelete());
			TestEqual(TEXT("Cached eligibility is stable"), Inherited->CanMoveAndDelete(), bProcessingOnly);
			TestTrue(TEXT("Locally added module is eligible"), Local->CanMoveAndDelete());
			TestTrue(TEXT("Native local eligibility agrees"), CanMoveAndDeleteModule(*Module, *Output, Context));
			TestTrue(TEXT("System module is eligible"), SystemItem->CanMoveAndDelete());
			TestTrue(TEXT("Native system eligibility agrees"), CanMoveAndDeleteModule(*SystemModule, *SystemOutput, FVersionedNiagaraEmitter()));
			FText Message;
			TestEqual(TEXT("Inherited delete gate follows view policy"), Inherited->TestCanDeleteWithMessage(Message), bProcessingOnly);
		});
	}

	for (bool bReadOnly : {false, true})
	{
		It(bReadOnly ? "Read only stack callers reject mutations" : "Stack callers preserve enable refresh removal notifications and undo",
			[this, bReadOnly]()
		{
			AddCurveInput(*Module, "Curve");
			CreateModel(bReadOnly);
			UNiagaraStackModuleItem* Item = FindModuleItem(Module->NodeGuid);
			if (!Item)
			{
				return;
			}
			int32 EnableRefreshes = 0;
			int32 RemovalNotifications = 0;
			bool bCurveSelectionRefreshed = false;
			const FDelegateHandle EnableHandle = Item->OnRequestFullRefreshDeferred().AddLambda([&EnableRefreshes]() { ++EnableRefreshes; });
			const FDelegateHandle RemoveHandle = Item->OnModifiedGroupItems().AddLambda([&RemovalNotifications]() { ++RemovalNotifications; });
			UNiagaraCurveSelectionViewModel* Curves = Model->GetCurveSelectionViewModel();
			const FDelegateHandle CurveHandle = Curves->OnRefreshed().AddLambda([&bCurveSelectionRefreshed]() { bCurveSelectionRefreshed = true; });
			Item->SetIsEnabled(false);
			TestEqual(TEXT("Enabled cache respects read only policy"), Item->GetIsEnabled(), bReadOnly);
			TestEqual(TEXT("Enable refresh respects read only policy"), EnableRefreshes, bReadOnly ? 0 : 1);
			FText Message;
			TestEqual(TEXT("Delete UI eligibility respects read only policy"), Item->TestCanDeleteWithMessage(Message), !bReadOnly);
			bCurveSelectionRefreshed = false;
			{
				const FScopedTransaction Outer(Item->GetDeleteTransactionText());
				Item->Delete();
			}
			Item->OnRequestFullRefreshDeferred().Remove(EnableHandle);
			Item->OnModifiedGroupItems().Remove(RemoveHandle);
			Curves->OnRefreshed().Remove(CurveHandle);
			TestEqual(TEXT("Deletion respects read only policy"), Graph->Nodes.Contains(Module), bReadOnly);
			TestEqual(TEXT("Removal broadcasts once when allowed"), RemovalNotifications, bReadOnly ? 0 : 1);
			TestEqual(TEXT("DI removal refreshes curve selection before returning"), bCurveSelectionRefreshed, !bReadOnly);
			if (!bReadOnly)
			{
				TestTrue(TEXT("Undo caller removal succeeds"), GEditor->UndoTransaction());
				TestTrue(TEXT("Undo restores caller module"), Graph->Nodes.Contains(Module));
				TestTrue(TEXT("Undo caller enable succeeds"), GEditor->UndoTransaction());
				TestEqual(TEXT("Undo restores enabled state"), Module->GetDesiredEnabledState(), ENodeEnabledState::Enabled);
			}
		});
	}

	It("Native enable updates open read only views and ignores unrelated or finalized items", [this]()
	{
		CreateModel(true);
		UNiagaraStackModuleItem* Item = FindModuleItem(Module->NodeGuid);
		UNiagaraStackModuleItem* Neighbor = FindModuleItem(NextModule->NodeGuid);
		int32 Refreshes = 0;
		int32 NeighborRefreshes = 0;
		const FDelegateHandle ItemHandle = Item->OnRequestFullRefreshDeferred().AddLambda([&Refreshes]() { ++Refreshes; });
		const FDelegateHandle NeighborHandle = Neighbor->OnRequestFullRefreshDeferred().AddLambda([&NeighborRefreshes]() { ++NeighborRefreshes; });

		SetModuleEnabled(*Module, false);
		TestFalse(TEXT("Direct native edit updates the read only view cache"), Item->GetIsEnabled());
		TestEqual(TEXT("Matching view requests one refresh"), Refreshes, 1);
		TestEqual(TEXT("Unrelated module requests no refresh"), NeighborRefreshes, 0);
		TestTrue(TEXT("Unrelated module remains enabled"), Neighbor->GetIsEnabled());

		Item->OnRequestFullRefreshDeferred().Remove(ItemHandle);
		Neighbor->OnRequestFullRefreshDeferred().Remove(NeighborHandle);
		const FGuid ModuleId = Module->NodeGuid;
		TestTrue(TEXT("Undo native enable succeeds with views attached"), GEditor->UndoTransaction());
		Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->Tick();
		TestTrue(TEXT("Undo refreshes the visible enabled state"), FindModuleItem(ModuleId)->GetIsEnabled());
		TestTrue(TEXT("Redo native enable succeeds with views attached"), GEditor->RedoTransaction());
		Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->Tick();
		Item = FindModuleItem(ModuleId);
		TestFalse(TEXT("Redo refreshes the visible disabled state"), Item->GetIsEnabled());

		TStrongObjectPtr<UNiagaraStackModuleItem> RetainedItem(Item);
		Model->Cleanup();
		Model.Reset();
		TestTrue(TEXT("Owner cleanup finalizes the retained item"), Item->IsFinalized());
		TestFalse(TEXT("Finalized item unbinds removal"), OnModuleRemoved().IsBoundToObject(Item));
		Refreshes = 0;
		const FDelegateHandle FinalizedHandle = Item->OnRequestFullRefreshDeferred().AddLambda([&Refreshes]() { ++Refreshes; });
		SetModuleEnabled(Item->GetModuleNode(), true);
		TestEqual(TEXT("Finalized item receives no operation callback"), Refreshes, 0);
		Item->OnRequestFullRefreshDeferred().Remove(FinalizedHandle);
	});

	It("Native removal updates open views once and defers the stack rebuild", [this]()
	{
		AddCurveInput(*Module, "Curve");
		CreateModel();
		const FGuid ModuleId = Module->NodeGuid;
		UNiagaraStackModuleItem* Item = FindModuleItem(ModuleId);
		UNiagaraStackModuleItem* Neighbor = FindModuleItem(NextModule->NodeGuid);
		int32 ItemNotifications = 0;
		int32 NeighborNotifications = 0;
		int32 CurveRefreshes = 0;
		const FDelegateHandle ItemHandle = Item->OnModifiedGroupItems().AddLambda([&ItemNotifications]() { ++ItemNotifications; });
		const FDelegateHandle NeighborHandle = Neighbor->OnModifiedGroupItems().AddLambda([&NeighborNotifications]() { ++NeighborNotifications; });
		UNiagaraCurveSelectionViewModel* Curves = Model->GetCurveSelectionViewModel();
		const FDelegateHandle CurveHandle = Curves->OnRefreshed().AddLambda([&CurveRefreshes]() { ++CurveRefreshes; });

		TestTrue(TEXT("Native removal with live views succeeds"), RemoveModule(*System, EmitterHandle(), *Module));
		TestEqual(TEXT("Matching item forwards removal once"), ItemNotifications, 1);
		TestEqual(TEXT("Unrelated item does not forward removal"), NeighborNotifications, 0);
		TestEqual(TEXT("Module removal refreshes curves before returning"), CurveRefreshes, 1);
		TestFalse(TEXT("Item remains live until deferred refresh"), Item->IsFinalized());
		Item->OnModifiedGroupItems().Remove(ItemHandle);
		Neighbor->OnModifiedGroupItems().Remove(NeighborHandle);
		Model->Tick(0.0f);
		TestEqual(TEXT("System handles removed curves once despite multiple stack items"), CurveRefreshes, 1);
		Curves->OnRefreshed().Remove(CurveHandle);

		UNiagaraStackViewModel* Stack = Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel();
		Stack->Tick();
		TestTrue(TEXT("Deferred refresh finalizes the removed item"), Item->IsFinalized());
		TArray<UNiagaraStackModuleItem*> Items;
		Stack->GetRootEntry()->GetUnfilteredChildrenOfType(Items, true);
		TestFalse(TEXT("Removed module is absent from the visible stack"), Items.ContainsByPredicate(
			[ModuleId](UNiagaraStackModuleItem* Entry) { return Entry->GetModuleNode().NodeGuid == ModuleId; }));

		TestTrue(TEXT("Undo removal with live views succeeds"), GEditor->UndoTransaction());
		Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->Tick();
		TestNotNull(TEXT("Undo restores the visible module"), FindModuleItem(ModuleId));
		TestTrue(TEXT("Redo removal with live views succeeds"), GEditor->RedoTransaction());
		Stack = Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel();
		Stack->Tick();
		Items.Reset();
		Stack->GetRootEntry()->GetUnfilteredChildrenOfType(Items, true);
		TestFalse(TEXT("Redo removes the visible module"), Items.ContainsByPredicate(
			[ModuleId](UNiagaraStackModuleItem* Entry) { return Entry->GetModuleNode().NodeGuid == ModuleId; }));
	});

	for (bool bSystemGraph : { false, true })
	{
		It(bSystemGraph ? TEXT("System input removal invalidates runtime data synchronously") : TEXT("Emitter input removal invalidates runtime data synchronously"), [this, bSystemGraph]()
		{
			CreateModel();
			UNiagaraGraph* EditedGraph = bSystemGraph ? CastChecked<UNiagaraScriptSource>(System->GetSystemSpawnScript()->GetLatestSource())->NodeGraph.Get() : Graph;
			UNiagaraNodeFunctionCall* EditedModule = bSystemGraph ? AddAssignment(*EditedGraph->FindOutputNode(ENiagaraScriptUsage::SystemSpawnScript), "System.GraphRemoval") : Module;
			UNiagaraNodeInput* Curve = AddCurveInput(*EditedModule, "Curve");
			UEdGraphPin* Override = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*EditedModule, FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle("Curve"), EditedModule));
			if (!TestNotNull(TEXT("Input override exists"), Override))
			{
				return;
			}

			System->RequestCompile(false);
			System->WaitForCompilationComplete(false, false);
			const TSharedPtr<const FNiagaraScriptRuntimeData> RuntimeBefore = System->GetScriptRuntimeData(nullptr, *System->GetSystemSpawnScript());
			if (!TestTrue(TEXT("Compiled runtime data is available"), RuntimeBefore.IsValid()))
			{
				return;
			}

			{
				const FScopedTransaction Transaction(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "RemoveCurveNode", "Remove curve input"));
				FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
			}

			TestFalse(TEXT("DI node is removed"), EditedGraph->Nodes.Contains(Curve));
			const TSharedPtr<const FNiagaraScriptRuntimeData> RuntimeAfter = System->GetScriptRuntimeData(nullptr, *System->GetSystemSpawnScript());
			TestTrue(TEXT("Input removal invalidates DI runtime data synchronously"), RuntimeAfter.IsValid() && RuntimeAfter != RuntimeBefore);
		});
	}

	It("Recursive input removal completes once after all nested nodes are removed", [this]()
	{
		CreateModel();
		TSharedPtr<FNiagaraScratchPadScriptViewModel> DynamicScript = Model->GetScriptScratchPadViewModel()->CreateNewScript(ENiagaraScriptUsage::DynamicInput, ENiagaraScriptUsage::EmitterSpawnScript, FNiagaraTypeDefinition::GetFloatDef());
		if (!TestTrue(TEXT("Dynamic script authoring succeeds"), DynamicScript.IsValid()))
		{
			return;
		}

		const FNiagaraParameterHandle Input = FNiagaraParameterHandle::CreateModuleParameterHandle(Module->GetAssignmentTargets()[0].GetName());
		const FNiagaraParameterHandle AliasedInput = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(Input, Module);
		UEdGraphPin& Override = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*Module, AliasedInput, FNiagaraTypeDefinition::GetFloatDef(), FGuid(), FGuid());
		UNiagaraNodeFunctionCall* DynamicNode = nullptr;
		FNiagaraStackGraphUtilities::SetDynamicInputForFunctionInput(Override, DynamicScript->GetOriginalScript(), DynamicNode);
		if (!TestNotNull(TEXT("Dynamic input authoring succeeds"), DynamicNode))
		{
			return;
		}

		// Retained overrides can outlive their inputs in the source script.
		UNiagaraNodeInput* FirstCurve = AddCurveInput(*DynamicNode, "FirstCurve");
		UNiagaraNodeInput* SecondCurve = AddCurveInput(*DynamicNode, "SecondCurve");
		int32 Completions = 0;
		const FDelegateHandle CompletionHandle = UE::Niagara::AssetOperations::OnDataInterfacesRemoved().AddLambda([this, DynamicNode, FirstCurve, SecondCurve, &Completions](const UNiagaraGraph& ChangedGraph, const TArray<UNiagaraDataInterface*>& RemovedDataInterfaces)
		{
			if (&ChangedGraph != Graph)
			{
				return;
			}

			++Completions;
			TestTrue(TEXT("Notification contains exactly both nested DIs"), RemovedDataInterfaces.Num() == 2 && RemovedDataInterfaces.Contains(FirstCurve->GetDataInterface()) && RemovedDataInterfaces.Contains(SecondCurve->GetDataInterface()));
			TestFalse(TEXT("Completion runs after the dynamic input leaves the graph"), Graph->Nodes.Contains(DynamicNode));
			TestFalse(TEXT("Completion runs after the first DI leaves the graph"), Graph->Nodes.Contains(FirstCurve));
			TestFalse(TEXT("Completion runs after the second DI leaves the graph"), Graph->Nodes.Contains(SecondCurve));
		});
		ON_SCOPE_EXIT
		{
			UE::Niagara::AssetOperations::OnDataInterfacesRemoved().Remove(CompletionHandle);
		};
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "RemoveNestedInput", "Remove dynamic input"));
			FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(Override);
			TestEqual(TEXT("Recursive input removal completes once before returning"), Completions, 1);
		}

		TestTrue(TEXT("Recursive removal is undoable"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the dynamic input and nested DIs"), Graph->Nodes.Contains(DynamicNode) && Graph->Nodes.Contains(FirstCurve) && Graph->Nodes.Contains(SecondCurve));
	});

	It("Script updates notify when removing obsolete input overrides", [this]()
	{
		CreateModel();
		if (!TestNotNull(TEXT("Assignment has a function script"), Module->FunctionScript.Get()))
		{
			return;
		}

		// An override can remain after its input has been removed from the script.
		UNiagaraNodeInput* Curve = AddCurveInput(*Module, "ObsoleteCurve");
		int32 Notifications = 0;
		const FDelegateHandle RemovalHandle = UE::Niagara::AssetOperations::OnDataInterfacesRemoved().AddLambda([this, Curve, &Notifications](const UNiagaraGraph& ChangedGraph, const TArray<UNiagaraDataInterface*>& RemovedDataInterfaces)
		{
			TestTrue(TEXT("Script update identifies its graph"), &ChangedGraph == Graph);
			TestTrue(TEXT("Script update reports the removed DI"), RemovedDataInterfaces == TArray<UNiagaraDataInterface*>{Curve->GetDataInterface()});
			TestFalse(TEXT("Notification follows node removal"), Graph->Nodes.Contains(Curve));
			++Notifications;
		});
		ON_SCOPE_EXIT
		{
			UE::Niagara::AssetOperations::OnDataInterfacesRemoved().Remove(RemovalHandle);
		};
		{
			const FScopedTransaction Transaction(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "UpdateInputOverrides", "Update input overrides"));
			FNiagaraScriptVersionUpgradeContext UpgradeContext;
			UpgradeContext.ConstantResolver = FCompileConstantResolver(System->GetEmitterHandles()[0].GetInstance(), ENiagaraScriptUsage::EmitterSpawnScript);
			Module->UpdateOverridePins(UpgradeContext);
		}

		TestEqual(TEXT("Script update publishes once for its obsolete override"), Notifications, 1);
		TestTrue(TEXT("Script update remains undoable"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the removed curve"), Graph->Nodes.Contains(Curve));
	});

	It("Input removal publishes without a view model and ignores unrelated or cleaned views", [this]()
	{
		UNiagaraNodeInput* Curve = AddCurveInput(*Module, "Curve");
		UEdGraphPin* Override = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(*Module, FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle("Curve"), Module));
		if (!TestNotNull(TEXT("Input override exists"), Override))
		{
			return;
		}

		TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.MessageLogGuid = FGuid::NewGuid();
		TSharedRef<FNiagaraSystemViewModel> OtherModel = MakeShared<FNiagaraSystemViewModel>();
		OtherModel->Initialize(*OtherSystem, Options);
		int32 OtherRefreshes = 0;
		const FDelegateHandle OtherHandle = OtherModel->GetCurveSelectionViewModel()->OnRefreshed().AddLambda([&OtherRefreshes]()
		{
			++OtherRefreshes;
		});
		int32 Notifications = 0;
		const FDelegateHandle RemovalHandle = UE::Niagara::AssetOperations::OnDataInterfacesRemoved().AddLambda([this, Curve, &Notifications](const UNiagaraGraph& ChangedGraph, const TArray<UNiagaraDataInterface*>& RemovedDataInterfaces)
		{
			TestTrue(TEXT("Notification identifies the edited graph"), &ChangedGraph == Graph);
			++Notifications;
			TestTrue(TEXT("Notification reports the removed DI"), RemovedDataInterfaces == TArray<UNiagaraDataInterface*>{Curve->GetDataInterface()});
		});
		ON_SCOPE_EXIT
		{
			UE::Niagara::AssetOperations::OnDataInterfacesRemoved().Remove(RemovalHandle);
			OtherModel->GetCurveSelectionViewModel()->OnRefreshed().Remove(OtherHandle);
			OtherModel->Cleanup();
		};

		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
		TestEqual(TEXT("Native input removal publishes without an owning view model"), Notifications, 1);
		TestEqual(TEXT("Unrelated view ignores input removal"), OtherRefreshes, 0);
		TestFalse(TEXT("Input node is removed"), Graph->Nodes.Contains(Curve));
		CreateModel();
		TestTrue(TEXT("Matching view subscribes"), UE::Niagara::AssetOperations::OnDataInterfacesRemoved().IsBoundToObject(Model.Get()));
		int32 MatchingRefreshes = 0;
		const FDelegateHandle MatchingHandle = Model->GetCurveSelectionViewModel()->OnRefreshed().AddLambda([&MatchingRefreshes]()
		{
			++MatchingRefreshes;
		});
		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
		TestEqual(TEXT("Empty removal does not refresh the matching view"), MatchingRefreshes, 0);
		const FNiagaraVariableBase LinkedCurve(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), "User.LinkedCurve");
		FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(*Override, LinkedCurve, {LinkedCurve});
		TestEqual(TEXT("Linked parameter creates a value node"), Override->LinkedTo.Num(), 1);
		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
		TestTrue(TEXT("Non-DI value node is removed"), Override->LinkedTo.IsEmpty());
		TestEqual(TEXT("Non-DI removal does not refresh the matching view"), MatchingRefreshes, 0);
		Model->GetCurveSelectionViewModel()->OnRefreshed().Remove(MatchingHandle);
		Model->Cleanup();
		TestFalse(TEXT("Cleaned view unsubscribes"), UE::Niagara::AssetOperations::OnDataInterfacesRemoved().IsBoundToObject(Model.Get()));
		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*Override);
		TestEqual(TEXT("Empty and non-DI removals publish no DI events"), Notifications, 1);
		TestEqual(TEXT("Unrelated view remains unchanged"), OtherRefreshes, 0);
	});

	It("Unrelated and cleaned system views do not handle removed data interfaces", [this]()
	{
		AddCurveInput(*Module, "Curve");
		CreateModel();
		TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
		TSharedRef<FNiagaraSystemViewModel> OtherModel = MakeShared<FNiagaraSystemViewModel>();
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		OtherModel->Initialize(*OtherSystem, Options);
		int32 OtherCurveRefreshes = 0;
		UNiagaraCurveSelectionViewModel* OtherCurves = OtherModel->GetCurveSelectionViewModel();
		const FDelegateHandle OtherHandle = OtherCurves->OnRefreshed().AddLambda([&OtherCurveRefreshes]() { ++OtherCurveRefreshes; });

		Model->Cleanup();
		TestTrue(TEXT("Removal succeeds after matching view cleanup"), RemoveModule(*System, EmitterHandle(), *Module));
		TestEqual(TEXT("Other asset's view ignores removal"), OtherCurveRefreshes, 0);
		OtherCurves->OnRefreshed().Remove(OtherHandle);
		OtherModel->Cleanup();
		OtherSystem->KillAllActiveCompilations();
		Model.Reset();
	});

	It("Disabled owners retain the delete UI gate", [this]()
	{
		System->GetEmitterHandles()[0].SetIsEnabled(false, *System, false);
		CreateModel();
		UNiagaraStackModuleItem* Item = FindModuleItem(Module->NodeGuid);
		if (!Item)
		{
			return;
		}
		FText Message;
		TestFalse(TEXT("Disabled owner cannot delete from UI"), Item->TestCanDeleteWithMessage(Message));
		TestEqual(TEXT("Disabled owner message is preserved"), Message.ToString(),
			NSLOCTEXT("NiagaraStackModuleItem", "CantDeleteOwnerDisabledToolTip",
				"This module can not be deleted because its owner is disabled.").ToString());
		TestTrue(TEXT("Owner gate does not change native inheritance eligibility"), Item->CanMoveAndDelete());
	});

	Describe("Removing a Set Parameters module", [this]()
	{
		BeforeEach([this]()
		{
			// These remove modules other than the fixture's, which its removal check expects.
			OnModuleRemoved().Remove(RemovedDelegateHandle);
			RemovalColor = FNiagaraVariable(FNiagaraTypeDefinition::GetColorDef(), FName("Particles.RemovalColor"));
			const FVersionedNiagaraEmitter Instance = System->GetEmitterHandles()[0].GetInstance();
			Sprite = NewObject<UNiagaraSpriteRendererProperties>(Instance.Emitter, NAME_None, RF_Transactional);
			Instance.Emitter->AddRenderer(Sprite, Instance.Version);
			UpdateOutput = Graph->FindOutputNode(ENiagaraScriptUsage::ParticleUpdateScript);
		});

		It("Clears a renderer binding to a parameter only it wrote, with no editor open, in one undo step", [this]()
		{
			UNiagaraNodeAssignment* Write = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ RemovalColor }, *UpdateOutput, INDEX_NONE, { FString() });
			if (!TestNotNull(TEXT("The Set Parameters module is added"), Write) || !TestTrue(TEXT("The sprite binds the colour"), SetParameterBinding(*Sprite, Sprite->ColorBinding, RemovalColor, false)))
			{
				return;
			}
			GEditor->Trans->Reset(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "Bound", "Colour bound"));
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Cleared(OnParameterUsersRemoved());
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, EmitterHandle(), *Write));
			TestTrue(TEXT("The binding is reset"), IsParameterBindingAtDefault(*Sprite, Sprite->ColorBinding));
			TestEqual(TEXT("The cleanup is announced once, inside the transaction"), Cleared.CountInsideTransaction, 1);
			TestEqual(TEXT("It is one undo step"), GEditor->Trans->GetQueueLength(), 1);
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestTrue(TEXT("Undo brings the module back"), Graph->Nodes.Contains(Write));
			TestEqual(TEXT("Undo restores the binding"), Sprite->ColorBinding.GetParamMapBindableVariable().GetName(), RemovalColor.GetName());
			TestTrue(TEXT("Redo"), GEditor->RedoTransaction());
			TestTrue(TEXT("Redo resets the binding again"), IsParameterBindingAtDefault(*Sprite, Sprite->ColorBinding));
		});

		It("Keeps the binding while another module still writes the parameter", [this]()
		{
			UNiagaraNodeAssignment* Write = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ RemovalColor }, *UpdateOutput, INDEX_NONE, { FString() });
			TestNotNull(TEXT("A second module writes the colour"), FNiagaraStackGraphUtilities::AddParameterModuleToStack({ RemovalColor }, *UpdateOutput, INDEX_NONE, { FString() }));
			if (!TestNotNull(TEXT("The Set Parameters module is added"), Write) || !TestTrue(TEXT("The sprite binds the colour"), SetParameterBinding(*Sprite, Sprite->ColorBinding, RemovalColor, false)))
			{
				return;
			}
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Cleared(OnParameterUsersRemoved());
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, EmitterHandle(), *Write));
			TestEqual(TEXT("The binding is kept"), Sprite->ColorBinding.GetParamMapBindableVariable().GetName(), RemovalColor.GetName());
			TestEqual(TEXT("Nothing is announced"), Cleared.Count, 0);
		});

		It("Clears a stack context target in the namespace of the simulation stage it runs in", [this]()
		{
			UNiagaraSimulationStageBase* Stage = AddSimulationStage(System->GetEmitterHandles()[0].GetInstance(), UNiagaraSimulationStageGeneric::StaticClass(), INDEX_NONE, false);
			UNiagaraNodeOutput* StageOutput = Stage != nullptr ? Graph->FindOutputNode(ENiagaraScriptUsage::ParticleSimulationStageScript, Stage->Script->GetUsageId()) : nullptr;
			if (!TestNotNull(TEXT("The stage has a stack"), StageOutput))
			{
				return;
			}
			const FNiagaraVariable StackContextColor(RemovalColor.GetType(), FName("StackContext.RemovalColor"));
			UNiagaraNodeAssignment* Write = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ StackContextColor }, *StageOutput, INDEX_NONE, { FString() });
			if (!TestNotNull(TEXT("The stage writes the colour"), Write) || !TestTrue(TEXT("The sprite binds the particle colour"), SetParameterBinding(*Sprite, Sprite->ColorBinding, RemovalColor, false)))
			{
				return;
			}
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, EmitterHandle(), *Write));
			TestTrue(TEXT("The particle binding is reset"), IsParameterBindingAtDefault(*Sprite, Sprite->ColorBinding));
		});

		It("Records the system when it removes an exposed User parameter, and opens no transaction when there is nothing to clear", [this]()
		{
			const FNiagaraVariable UserValue(FNiagaraTypeDefinition::GetFloatDef(), FName("User.RemovalValue"));
			AddUserParameter(*System, UserValue, false);
			GEditor->Trans->Reset(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "UserAdded", "User parameter added"));
			RemoveUnreferencedParameterUsers(*System, FNiagaraEmitterHandle(), { FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("Module.NotAParameterUser")) });
			TestEqual(TEXT("Nothing to clear records nothing"), GEditor->Trans->GetQueueLength(), 0);
			RemoveUnreferencedParameterUsers(*System, FNiagaraEmitterHandle(), { UserValue });
			TestEqual(TEXT("The exposed parameter is removed"), System->GetExposedParameters().IndexOf(UserValue), INDEX_NONE);
			TestEqual(TEXT("It is one undo step"), GEditor->Trans->GetQueueLength(), 1);
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestTrue(TEXT("Undo restores the exposed parameter"), System->GetExposedParameters().IndexOf(UserValue) != INDEX_NONE);
		});

		It("Runs once with an editor open, refreshing its views from the native notification only", [this]()
		{
			UNiagaraNodeAssignment* Write = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ RemovalColor }, *UpdateOutput, INDEX_NONE, { FString() });
			if (!TestNotNull(TEXT("The Set Parameters module is added"), Write) || !TestTrue(TEXT("The sprite binds the colour"), SetParameterBinding(*Sprite, Sprite->ColorBinding, RemovalColor, false)))
			{
				return;
			}
			CreateModel();
			TSharedRef<FNiagaraSystemToolkitParameterPanelViewModel> Panel = MakeShared<FNiagaraSystemToolkitParameterPanelViewModel>(Model.ToSharedRef());
			Panel->Init({});
			ON_SCOPE_EXIT
			{
				Panel->Cleanup();
			};
			TestTrue(TEXT("The panel listens to the native notification"), OnParameterUsersRemoved().IsBoundToObject(&Panel.Get()));
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Cleared(OnParameterUsersRemoved());
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Relayed(Model->OnParameterRemovedExternally());
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, EmitterHandle(), *Write));
			TestTrue(TEXT("The binding is reset"), IsParameterBindingAtDefault(*Sprite, Sprite->ColorBinding));
			TestEqual(TEXT("The cleanup runs once"), Cleared.Count, 1);
			TestEqual(TEXT("The view model no longer relays the targets to the panel"), Relayed.Count, 0);
		});

		It("Deleting one Set Parameters entry in the stack clears what read it", [this]()
		{
			const FNiagaraVariable KeptValue(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.KeptValue"));
			UNiagaraNodeAssignment* Write = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ RemovalColor, KeptValue }, *UpdateOutput, INDEX_NONE, { FString(), TEXT("0.0") });
			if (!TestNotNull(TEXT("The Set Parameters module is added"), Write) || !TestTrue(TEXT("The sprite binds the colour"), SetParameterBinding(*Sprite, Sprite->ColorBinding, RemovalColor, false)))
			{
				return;
			}
			CreateModel();
			UNiagaraStackModuleItem* Item = FindModuleItem(Write->NodeGuid);
			TArray<UNiagaraStackFunctionInput*> Inputs;
			if (Item != nullptr)
			{
				Item->GetUnfilteredChildrenOfType(Inputs, true);
			}
			UNiagaraStackFunctionInput** ColorInput = Inputs.FindByPredicate([this](const UNiagaraStackFunctionInput* Input) { return Input->GetInputParameterHandle().GetName() == RemovalColor.GetName(); });
			if (!TestNotNull(TEXT("The stack lists the colour entry"), ColorInput))
			{
				return;
			}
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Relayed(Model->OnParameterRemovedExternally());
			(*ColorInput)->DeleteInput();
			TestTrue(TEXT("The binding is reset"), IsParameterBindingAtDefault(*Sprite, Sprite->ColorBinding));
			TestTrue(TEXT("The other entry stays"), Write->GetAssignmentTargets().Contains(KeptValue));
			TestEqual(TEXT("The cleanup's own notification refreshes the views"), Relayed.Count, 0);
		});

		It("Deleting an entry another module still writes keeps the binding and still refreshes the parameter panel", [this]()
		{
			const FNiagaraVariable KeptValue(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.KeptValue"));
			UNiagaraNodeAssignment* Write = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ RemovalColor, KeptValue }, *UpdateOutput, INDEX_NONE, { FString(), TEXT("0.0") });
			TestNotNull(TEXT("A second module writes the colour"), FNiagaraStackGraphUtilities::AddParameterModuleToStack({ RemovalColor }, *UpdateOutput, INDEX_NONE, { FString() }));
			if (!TestNotNull(TEXT("The Set Parameters module is added"), Write) || !TestTrue(TEXT("The sprite binds the colour"), SetParameterBinding(*Sprite, Sprite->ColorBinding, RemovalColor, false)))
			{
				return;
			}
			CreateModel();
			UNiagaraStackModuleItem* Item = FindModuleItem(Write->NodeGuid);
			TArray<UNiagaraStackFunctionInput*> Inputs;
			if (Item != nullptr)
			{
				Item->GetUnfilteredChildrenOfType(Inputs, true);
			}
			UNiagaraStackFunctionInput** ColorInput = Inputs.FindByPredicate([this](const UNiagaraStackFunctionInput* Input) { return Input->GetInputParameterHandle().GetName() == RemovalColor.GetName(); });
			if (!TestNotNull(TEXT("The stack lists the colour entry"), ColorInput))
			{
				return;
			}
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Cleared(OnParameterUsersRemoved());
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Relayed(Model->OnParameterRemovedExternally());
			(*ColorInput)->DeleteInput();
			TestEqual(TEXT("The binding is kept"), Sprite->ColorBinding.GetParamMapBindableVariable().GetName(), RemovalColor.GetName());
			TestEqual(TEXT("Nothing is cleared"), Cleared.Count, 0);
			TestEqual(TEXT("The relay asks the parameter panel to refresh"), Relayed.Count, 1);
		});

		It("Runs once with two editors open on the system, each refreshing its own views", [this]()
		{
			UNiagaraNodeAssignment* Write = FNiagaraStackGraphUtilities::AddParameterModuleToStack({ RemovalColor }, *UpdateOutput, INDEX_NONE, { FString() });
			if (!TestNotNull(TEXT("The Set Parameters module is added"), Write) || !TestTrue(TEXT("The sprite binds the colour"), SetParameterBinding(*Sprite, Sprite->ColorBinding, RemovalColor, false)))
			{
				return;
			}
			AddCurveInput(*Write, "Curve");
			CreateModel();
			TSharedRef<FNiagaraSystemViewModel> SecondModel = MakeShared<FNiagaraSystemViewModel>();
			FNiagaraSystemViewModelOptions Options;
			Options.bCanAutoCompile = false;
			Options.bCanSimulate = false;
			Options.bCompileForEdit = false;
			Options.MessageLogGuid = FGuid::NewGuid();
			SecondModel->Initialize(*System, Options);
			int32 FirstCurveRefreshes = 0;
			int32 SecondCurveRefreshes = 0;
			UNiagaraCurveSelectionViewModel* FirstCurves = Model->GetCurveSelectionViewModel();
			UNiagaraCurveSelectionViewModel* SecondCurves = SecondModel->GetCurveSelectionViewModel();
			const FDelegateHandle FirstHandle = FirstCurves->OnRefreshed().AddLambda([&FirstCurveRefreshes]() { ++FirstCurveRefreshes; });
			const FDelegateHandle SecondHandle = SecondCurves->OnRefreshed().AddLambda([&SecondCurveRefreshes]() { ++SecondCurveRefreshes; });
			ON_SCOPE_EXIT
			{
				FirstCurves->OnRefreshed().Remove(FirstHandle);
				SecondCurves->OnRefreshed().Remove(SecondHandle);
				SecondModel->Cleanup();
			};
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Cleared(OnParameterUsersRemoved());
			FNiagaraEditorTestUtilities::TScopedDelegateCounter FirstRelayed(Model->OnParameterRemovedExternally());
			FNiagaraEditorTestUtilities::TScopedDelegateCounter SecondRelayed(SecondModel->OnParameterRemovedExternally());
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, EmitterHandle(), *Write));
			TestTrue(TEXT("The binding is reset"), IsParameterBindingAtDefault(*Sprite, Sprite->ColorBinding));
			TestEqual(TEXT("The cleanup runs once, not once per editor"), Cleared.Count, 1);
			TestEqual(TEXT("Neither editor relays the targets"), FirstRelayed.Count + SecondRelayed.Count, 0);
			TestEqual(TEXT("The first editor refreshes its curves once"), FirstCurveRefreshes, 1);
			TestEqual(TEXT("The second editor refreshes its curves once"), SecondCurveRefreshes, 1);
		});

		It("Refreshes every emitter's stack for cleared User or System parameters, and only the named emitter's for its own", [this]()
		{
			const FGuid OtherId = AddEmitter(*System, *BaseEmitter, BaseEmitter->GetExposedVersion().VersionGuid, true, false);
			if (!TestTrue(TEXT("A second emitter is added"), OtherId.IsValid()))
			{
				return;
			}
			CreateModel();
			UNiagaraStackViewModel* Named = Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel();
			UNiagaraStackViewModel* Other = Model->GetEmitterHandleViewModelById(OtherId)->GetEmitterStackViewModel();
			// A refresh restarts the stack's search, which completes on the same tick when there is no search text.
			Named->Tick();
			Other->Tick();
			int32 NamedRefreshes = 0;
			int32 OtherRefreshes = 0;
			const FDelegateHandle NamedHandle = Named->OnSearchCompleted().AddLambda([&NamedRefreshes](const FNiagaraStackSearchConfig&) { ++NamedRefreshes; });
			const FDelegateHandle OtherHandle = Other->OnSearchCompleted().AddLambda([&OtherRefreshes](const FNiagaraStackSearchConfig&) { ++OtherRefreshes; });
			ON_SCOPE_EXIT
			{
				Named->OnSearchCompleted().Remove(NamedHandle);
				Other->OnSearchCompleted().Remove(OtherHandle);
			};
			OnParameterUsersRemoved().Broadcast(*System, EmitterHandle(), { RemovalColor });
			Named->Tick();
			Other->Tick();
			TestEqual(TEXT("A particle parameter refreshes the named emitter's stack"), NamedRefreshes, 1);
			TestEqual(TEXT("A particle parameter leaves the other emitter's stack alone"), OtherRefreshes, 0);
			OnParameterUsersRemoved().Broadcast(*System, EmitterHandle(), { FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("User.RemovalValue")) });
			Named->Tick();
			Other->Tick();
			TestEqual(TEXT("A User parameter refreshes the named emitter's stack"), NamedRefreshes, 2);
			TestEqual(TEXT("A User parameter refreshes the other emitter's stack too"), OtherRefreshes, 1);
		});
	});

	It("Removing a module with a data interface refreshes the system's compiled data without an editor", [this]()
	{
		AddCurveInput(*Module, "Curve");
		System->RequestCompile(true);
		System->WaitForCompilationComplete(true, false);
		const TSharedPtr<const FNiagaraScriptRuntimeData> Before = System->GetScriptRuntimeData(FGuid(), ENiagaraScriptUsage::SystemSpawnScript, FGuid());
		if (!TestTrue(TEXT("The system has runtime data"), Before.IsValid()))
		{
			return;
		}
		TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, EmitterHandle(), *Module));
		const TSharedPtr<const FNiagaraScriptRuntimeData> After = System->GetScriptRuntimeData(FGuid(), ENiagaraScriptUsage::SystemSpawnScript, FGuid());
		TestTrue(TEXT("The runtime data is rebuilt"), After.IsValid() && After != Before);
	});

	Describe("AddModule", [this]()
	{
		// A module script the system owns as a scratch pad, which particle update and simulation stage stacks can call.
		auto CreateOwnedModule = [this]()
		{
			UNiagaraScript* Script = FNiagaraEditorTestUtilities::CreateTestModuleScript({});
			Script->Rename(nullptr, System.Get(), REN_DontCreateRedirectors);
			Script->ClearFlags(RF_Transient);
			Script->GetLatestScriptData()->ModuleUsageBitmask = (1 << static_cast<int32>(ENiagaraScriptUsage::ParticleUpdateScript)) | (1 << static_cast<int32>(ENiagaraScriptUsage::ParticleSimulationStageScript));
			System->ScratchPadScripts.Add(Script);
			GEditor->Trans->Reset(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "AddSetup", "Add module test setup"));
			return Script;
		};
		auto UpdateModules = [this]()
		{
			TArray<UNiagaraNodeFunctionCall*> Modules;
			FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Graph->FindOutputNode(ENiagaraScriptUsage::ParticleUpdateScript), Modules);
			return Modules;
		};

		It("Inserts a module script at an index and requests a compile, in a transaction undo and redo replay", [this, CreateOwnedModule, UpdateModules]()
		{
			UNiagaraScript* Script = CreateOwnedModule();
			const int32 NumModules = UpdateModules().Num();
			System->KillAllActiveCompilations();
			UNiagaraNodeFunctionCall* First = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, 0);
			TestTrue(TEXT("Inserting at 0 puts it first"), First != nullptr && UpdateModules().Num() == NumModules + 1 && UpdateModules()[0] == First);
			TestTrue(TEXT("And requests a compile"), System->HasOutstandingCompilationRequests());
			UNiagaraNodeFunctionCall* Last = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE);
			TestTrue(TEXT("INDEX_NONE appends it"), Last != nullptr && UpdateModules().Last() == Last);
			TestTrue(TEXT("Each calls the script"), First != nullptr && Last != nullptr && First->FunctionScript == Script && Last->FunctionScript == Script);
			TestEqual(TEXT("Each add is a transaction"), GEditor->Trans->GetQueueLength(), 2);

			TestTrue(TEXT("Undo the append"), GEditor->UndoTransaction());
			TestTrue(TEXT("Undo the insert"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo leaves the stack as it was"), UpdateModules().Num(), NumModules);
			TestTrue(TEXT("Redo the insert"), GEditor->RedoTransaction());
			TestTrue(TEXT("Redo puts it first again"), UpdateModules().Num() == NumModules + 1 && UpdateModules()[0]->FunctionScript == Script);
		});

		It("Refuses before writing what CanAddModule refuses, saying why", [this, CreateOwnedModule, UpdateModules]()
		{
			// Built before CreateOwnedModule resets the history, as building it records transactions of its own.
			UNiagaraScript* Unowned = FNiagaraEditorTestUtilities::CreateTestModuleScript({});
			UNiagaraScript* Script = CreateOwnedModule();
			const int32 NumModules = UpdateModules().Num();
			auto TestRefused = [this, &UpdateModules, NumModules](const TCHAR* What, const FNiagaraEmitterHandle& InEmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, UNiagaraScript& InScript, int32 Index)
			{
				FText Reason;
				TestFalse(FString::Printf(TEXT("%s: CanAddModule refuses"), What), CanAddModule(*System, InEmitterHandle, Usage, UsageId, InScript, Index, Reason));
				TestFalse(FString::Printf(TEXT("%s: says why"), What), Reason.IsEmpty());
				TestNull(FString::Printf(TEXT("%s: AddModule refuses"), What), AddModule(*System, InEmitterHandle, Usage, UsageId, InScript, Index));
				TestEqual(FString::Printf(TEXT("%s: adds nothing"), What), UpdateModules().Num(), NumModules);
				TestEqual(FString::Printf(TEXT("%s: records no transaction"), What), GEditor->Trans->GetQueueLength(), 0);
			};
			TestRefused(TEXT("An index past the end"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, NumModules + 1);
			TestRefused(TEXT("A negative index other than INDEX_NONE"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, -2);
			TestRefused(TEXT("A stack the module does not support"), EmitterHandle(), ENiagaraScriptUsage::EmitterSpawnScript, FGuid(), *Script, INDEX_NONE);
			TestRefused(TEXT("A system stack with an emitter"), EmitterHandle(), ENiagaraScriptUsage::SystemSpawnScript, FGuid(), *Script, INDEX_NONE);
			TestRefused(TEXT("An emitter stack without one"), FNiagaraEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE);
			TestRefused(TEXT("A simulation stage the emitter does not have"), EmitterHandle(), ENiagaraScriptUsage::ParticleSimulationStageScript, FGuid::NewGuid(), *Script, INDEX_NONE);
			TestRefused(TEXT("A script that is not a module"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *System->GetSystemSpawnScript(), INDEX_NONE);
			TestRefused(TEXT("A module neither an asset nor the system's scratch pad"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Unowned, INDEX_NONE);
		});

		It("Calls the version asked for, and refuses a version the script lacks", [this, UpdateModules]()
		{
			UNiagaraScript* ShapeLocation = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Spawn/Location/V2/ShapeLocation.ShapeLocation"));
			const TArray<FNiagaraAssetVersion> Versions = ShapeLocation != nullptr ? ShapeLocation->GetAllAvailableVersions() : TArray<FNiagaraAssetVersion>();
			const FNiagaraAssetVersion* Other = Versions.FindByPredicate([ShapeLocation](const FNiagaraAssetVersion& Version) { return Version.VersionGuid != ShapeLocation->GetExposedVersion().VersionGuid; });
			if (ShapeLocation == nullptr || Other == nullptr)
			{
				AddError(TEXT("Shape Location has a version besides the exposed one"));
				return;
			}
			GEditor->Trans->Reset(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "VersionSetup", "Version test setup"));
			FAddModuleOptions Options;
			Options.Version = Other->VersionGuid;
			UNiagaraNodeFunctionCall* AddedModule = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid(), *ShapeLocation, INDEX_NONE, Options);
			TestTrue(TEXT("It calls the version asked for"), AddedModule != nullptr && AddedModule->SelectedScriptVersion == Other->VersionGuid);
			UNiagaraNodeFunctionCall* Exposed = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid(), *ShapeLocation, INDEX_NONE);
			TestTrue(TEXT("No version calls the exposed one"), Exposed != nullptr && Exposed->SelectedScriptVersion == ShapeLocation->GetExposedVersion().VersionGuid);

			FText Reason;
			TestFalse(TEXT("A version the script lacks is refused"), CanAddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid(), *ShapeLocation, INDEX_NONE, Reason, FGuid::NewGuid()));
			TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("has no version")));
			Options.Version = FGuid::NewGuid();
			const int32 QueueLength = GEditor->Trans->GetQueueLength();
			TestNull(TEXT("And not added"), AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid(), *ShapeLocation, INDEX_NONE, Options));
			TestEqual(TEXT("Recording nothing"), GEditor->Trans->GetQueueLength(), QueueLength);
		});

		It("Names the call and gives it the node id asked for, refusing an id the graph has", [this, CreateOwnedModule]()
		{
			UNiagaraScript* Script = CreateOwnedModule();
			FAddModuleOptions Options;
			Options.CallName = TEXT("Recreated");
			Options.NodeId = FGuid::NewGuid();
			UNiagaraNodeFunctionCall* Added = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE, Options);
			if (!TestNotNull(TEXT("The module is added"), Added))
			{
				return;
			}
			TestEqual(TEXT("With the name asked for"), Added->GetFunctionName(), FString(TEXT("Recreated")));
			TestEqual(TEXT("And the node id"), Added->NodeGuid, Options.NodeId);

			FText Reason;
			TestFalse(TEXT("The same id again is refused"), CanAddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE, Reason, FGuid(), Options.NodeId));
			TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("already used")));
			TestNull(TEXT("And not added"), AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE, Options));

			FAddSetParametersModuleOptions SetOptions;
			SetOptions.CallName = TEXT("SetMass");
			SetOptions.NodeId = FGuid::NewGuid();
			FSetParametersEntry Mass;
			Mass.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass"));
			UNiagaraNodeAssignment* SetModule = AddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { Mass }, INDEX_NONE, SetOptions);
			TestTrue(TEXT("A Set Parameters module takes them too"), SetModule != nullptr && SetModule->GetFunctionName() == TEXT("SetMass") && SetModule->NodeGuid == SetOptions.NodeId);
			SetOptions.NodeId = Options.NodeId;
			TestFalse(TEXT("And refuses a taken id"), CanAddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { Mass }, INDEX_NONE, Reason, SetOptions.NodeId));
		});

		It("Refuses a version for a script without versions", [this, CreateOwnedModule]()
		{
			UNiagaraScript* Script = CreateOwnedModule();
			if (!TestFalse(TEXT("The test module has no versions"), Script->IsVersioningEnabled()))
			{
				return;
			}
			FText Reason;
			TestFalse(TEXT("A version is refused"), CanAddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE, Reason, FGuid::NewGuid()));
			TestTrue(TEXT("Saying it takes none"), Reason.ToString().Contains(TEXT("is not versioned")));
			TestTrue(TEXT("No version is accepted"), CanAddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE, Reason));
		});

		It("Takes the target emitter's own scratch pads, not another emitter's", [this, UpdateModules]()
		{
			UNiagaraScript* Source = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor"));
			const FVersionedNiagaraEmitterData* EmitterData = System->GetEmitterHandles()[0].GetEmitterData();
			UNiagaraScratchPadContainer* Container = EmitterData != nullptr ? EmitterData->ScratchPads.Get() : nullptr;
			if (!TestNotNull(TEXT("The emitter has a scratch pad container"), Container) || !TestNotNull(TEXT("Scale Color loads"), Source))
			{
				return;
			}
			UNiagaraScript* EmitterScratchPad = UE::Niagara::AssetOperations::AddScratchPad(*Container, Container->Scripts, *Source, FName("EmitterScratchPad"), true, false);
			const int32 NumModules = UpdateModules().Num();
			UNiagaraNodeFunctionCall* AddedModule = EmitterScratchPad != nullptr ? AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *EmitterScratchPad, INDEX_NONE) : nullptr;
			TestTrue(TEXT("The emitter's own scratch pad is added"), AddedModule != nullptr && UpdateModules().Num() == NumModules + 1 && AddedModule->FunctionScript == EmitterScratchPad);

			TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
			FText Reason;
			TestFalse(TEXT("Another emitter's scratch pad is refused"), EmitterScratchPad != nullptr && CanAddModule(*OtherSystem, OtherSystem->GetEmitterHandles()[0], ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *EmitterScratchPad, INDEX_NONE, Reason));
			OtherSystem->KillAllActiveCompilations();
		});

		It("Takes a scratch pad a former parent left the emitter, but not one its parent still owns", [this, UpdateModules]()
		{
			UNiagaraScript* Source = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor"));
			FVersionedNiagaraEmitterData* EmitterData = System->GetEmitterHandles()[0].GetEmitterData();
			UNiagaraScratchPadContainer* Container = EmitterData != nullptr ? EmitterData->ParentScratchPads.Get() : nullptr;
			if (!TestNotNull(TEXT("The emitter has a parent scratch pad container"), Container) || !TestNotNull(TEXT("Scale Color loads"), Source))
			{
				return;
			}
			UNiagaraScript* ParentScratchPad = UE::Niagara::AssetOperations::AddScratchPad(*Container, Container->Scripts, *Source, FName("ParentScratchPad"), true, false);
			if (!TestNotNull(TEXT("The parent scratch pad is made"), ParentScratchPad) || !TestNotNull(TEXT("The fixture's emitter has a parent"), EmitterData->GetParent().Emitter.Get()))
			{
				return;
			}
			// A merge with the parent replaces these copies, so a local call would be left calling a discarded one.
			FText Reason;
			TestFalse(TEXT("With a parent, it is refused"), CanAddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *ParentScratchPad, INDEX_NONE, Reason));

			EmitterData->RemoveParent();
			const int32 NumModules = UpdateModules().Num();
			UNiagaraNodeFunctionCall* AddedModule = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *ParentScratchPad, INDEX_NONE);
			TestTrue(TEXT("Without a parent, the emitter's parent scratch pad is added"), AddedModule != nullptr && UpdateModules().Num() == NumModules + 1 && AddedModule->FunctionScript == ParentScratchPad);
		});

		It("Notifies once inside its transaction, and only the open stack it added to refreshes", [this, CreateOwnedModule]()
		{
			CreateModel();
			UNiagaraScript* Script = CreateOwnedModule();
			TArray<UNiagaraStackScriptItemGroup*> Groups;
			Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Groups, true);
			UNiagaraStackScriptItemGroup* const* UpdateGroup = Groups.FindByPredicate([](const UNiagaraStackScriptItemGroup* Group) { return Group->GetScriptUsage() == ENiagaraScriptUsage::ParticleUpdateScript; });
			UNiagaraStackScriptItemGroup* const* SpawnGroup = Groups.FindByPredicate([](const UNiagaraStackScriptItemGroup* Group) { return Group->GetScriptUsage() == ENiagaraScriptUsage::ParticleSpawnScript; });
			if (UpdateGroup == nullptr || SpawnGroup == nullptr)
			{
				AddError(TEXT("The open editor shows the particle spawn and update stacks"));
				return;
			}
			UNiagaraStackScriptItemGroup* Update = *UpdateGroup;
			UNiagaraStackScriptItemGroup* Spawn = *SpawnGroup;
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(OnModuleAdded());
			FNiagaraEditorTestUtilities::TScopedDelegateCounter SpawnRestructures(Spawn->OnStructureChanged());

			UNiagaraNodeFunctionCall* ModuleNode = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE);
			TestNotNull(TEXT("The add succeeds"), ModuleNode);
			TestEqual(TEXT("Adding notifies once"), Added.Count, 1);
			TestEqual(TEXT("Inside its transaction"), Added.CountInsideTransaction, 1);
			TestTrue(TEXT("For the system and the module"), Added.LastArguments.IsSet() && Added.LastArguments->Get<0>() == System.Get() && Added.LastArguments->Get<1>() == ModuleNode);
			TArray<UNiagaraStackModuleItem*> UpdateItems;
			Update->GetUnfilteredChildrenOfType(UpdateItems);
			TestTrue(TEXT("The open update stack lists it when the add returns"), UpdateItems.ContainsByPredicate([ModuleNode](const UNiagaraStackModuleItem* Item) { return &Item->GetModuleNode() == ModuleNode; }));
			TestEqual(TEXT("The spawn stack, in the same graph, is not rebuilt"), SpawnRestructures.Count, 0);

			TestNull(TEXT("A refused add"), AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::EmitterSpawnScript, FGuid(), *Script, INDEX_NONE));
			TestEqual(TEXT("Notifies nothing"), Added.Count, 1);

			Model->Cleanup();
			Model.Reset();
			TestFalse(TEXT("A closed editor's stacks unbind"), OnModuleAdded().IsBoundToObject(Update));
		});

		It("Moves the module to the nearest place its dependencies allow when asked, and not otherwise", [this, CreateOwnedModule, UpdateModules]()
		{
			// The fix-up reads the stack's modules from the open editor's view of the system, as the add menu always has one.
			CreateModel();
			UNiagaraScript* Provider = CreateOwnedModule();
			Provider->GetLatestScriptData()->ProvidedDependencies.Add(TEXT("TestDependency"));
			UNiagaraScript* Dependent = CreateOwnedModule();
			FNiagaraModuleDependency Dependency;
			Dependency.Id = TEXT("TestDependency");
			Dependency.Type = ENiagaraModuleDependencyType::PostDependency;
			Dependent->GetLatestScriptData()->RequiredDependencies.Add(Dependency);
			UNiagaraNodeFunctionCall* Provided = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Provider, INDEX_NONE);

			FAddModuleOptions Fixup;
			Fixup.bFixupIndexForDependencies = true;
			UNiagaraNodeFunctionCall* Moved = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Dependent, INDEX_NONE, Fixup);
			const TArray<UNiagaraNodeFunctionCall*> Modules = UpdateModules();
			TestTrue(TEXT("Appended, it runs just before the module its dependency must follow"), Provided != nullptr && Moved != nullptr && Modules.IndexOfByKey(Moved) == Modules.IndexOfByKey(Provided) - 1);
			UNiagaraNodeFunctionCall* Kept = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Dependent, INDEX_NONE);
			TestTrue(TEXT("Without the option, it stays where asked"), Kept != nullptr && UpdateModules().Last() == Kept);
		});

		It("Requests no compile when told not to, for an editor that compiles on its own setting", [this, CreateOwnedModule]()
		{
			UNiagaraScript* Script = CreateOwnedModule();
			System->KillAllActiveCompilations();
			FAddModuleOptions Options;
			Options.bRequestCompile = false;
			TestNotNull(TEXT("The add succeeds"), AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE, Options));
			TestFalse(TEXT("No compile is requested"), System->HasOutstandingCompilationRequests());
		});

		It("The stack's add menu adds through the native operation, refreshing its stack once and leaving the compile to Auto Compile", [this, CreateOwnedModule, UpdateModules]()
		{
			UNiagaraScript* Script = CreateOwnedModule();
			CreateModel();
			TArray<UNiagaraStackScriptItemGroup*> Groups;
			Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Groups, true);
			UNiagaraStackScriptItemGroup* const* UpdateGroup = Groups.FindByPredicate([](const UNiagaraStackScriptItemGroup* Group) { return Group->GetScriptUsage() == ENiagaraScriptUsage::ParticleUpdateScript; });
			if (UpdateGroup == nullptr || (*UpdateGroup)->GetAddUtilities() == nullptr)
			{
				AddError(TEXT("The open editor shows the particle update stack with its add menu"));
				return;
			}
			UNiagaraStackScriptItemGroup* Update = *UpdateGroup;
			TArray<TSharedRef<INiagaraStackItemGroupAddAction>> Actions;
			Update->GetAddUtilities()->GenerateAddActions(Actions);
			const FString ScratchPadName = FNiagaraEditorUtilities::FormatScriptName(Script->GetFName(), true).ToString();
			const TSharedRef<INiagaraStackItemGroupAddAction>* Action = Actions.FindByPredicate([&ScratchPadName](const TSharedRef<INiagaraStackItemGroupAddAction>& Candidate) { return Candidate->GetDisplayName().ToString() == ScratchPadName; });
			if (!TestNotNull(TEXT("The menu offers the system's scratch pad"), Action))
			{
				return;
			}

			const int32 NumModules = UpdateModules().Num();
			System->KillAllActiveCompilations();
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(OnModuleAdded());
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Restructures(Update->OnStructureChanged());
			Update->GetAddUtilities()->ExecuteAddAction(*Action, INDEX_NONE);
			TestTrue(TEXT("The menu adds the module"), UpdateModules().Num() == NumModules + 1 && UpdateModules().Last()->FunctionScript == Script);
			TestEqual(TEXT("Through the native operation, which notifies once"), Added.Count, 1);
			TestEqual(TEXT("The update stack rebuilds once, not again when the menu's add returns"), Restructures.Count, 1);
			TArray<UNiagaraStackModuleItem*> UpdateItems;
			Update->GetUnfilteredChildrenOfType(UpdateItems);
			TestEqual(TEXT("And lists it once"), UpdateItems.FilterByPredicate([Script](const UNiagaraStackModuleItem* Item) { return Item->GetModuleNode().FunctionScript == Script; }).Num(), 1);
			TestFalse(TEXT("With Auto Compile off, nothing requests a compile"), System->HasOutstandingCompilationRequests());
		});

		It("The stack's add menu adds a module asset through the native operation, fixing up its place only when appending", [this, UpdateModules]()
		{
			UNiagaraScript* Drag = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Update/Forces/Drag.Drag"));
			UNiagaraScript* Solver = LoadObject<UNiagaraScript>(nullptr, TEXT("/Niagara/Modules/Solvers/SolveForcesAndVelocity.SolveForcesAndVelocity"));
			if (!TestNotNull(TEXT("Drag loads"), Drag) || !TestNotNull(TEXT("The solver loads"), Solver))
			{
				return;
			}
			const bool bDragRunsBeforeSolver = Drag->GetLatestScriptData()->RequiredDependencies.ContainsByPredicate([](const FNiagaraModuleDependency& Dependency) { return Dependency.Id == FName(TEXT("SolveForcesAndVelocity")) && Dependency.Type == ENiagaraModuleDependencyType::PostDependency; });
			UNiagaraNodeFunctionCall* SolverNode = AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Solver, INDEX_NONE);
			if (!TestTrue(TEXT("Drag must run before the solver"), bDragRunsBeforeSolver) || !TestNotNull(TEXT("The solver is added"), SolverNode))
			{
				return;
			}
			CreateModel();
			TArray<UNiagaraStackScriptItemGroup*> Groups;
			Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Groups, true);
			UNiagaraStackScriptItemGroup* const* UpdateGroup = Groups.FindByPredicate([](const UNiagaraStackScriptItemGroup* Group) { return Group->GetScriptUsage() == ENiagaraScriptUsage::ParticleUpdateScript; });
			if (UpdateGroup == nullptr || (*UpdateGroup)->GetAddUtilities() == nullptr)
			{
				AddError(TEXT("The open editor shows the particle update stack with its add menu"));
				return;
			}
			UNiagaraStackScriptItemGroup* Update = *UpdateGroup;
			TArray<TSharedRef<INiagaraStackItemGroupAddAction>> Actions;
			Update->GetAddUtilities()->GenerateAddActions(Actions);
			const FString DragPath = Drag->GetPathName();
			const TSharedRef<INiagaraStackItemGroupAddAction>* Action = Actions.FindByPredicate([&DragPath](const TSharedRef<INiagaraStackItemGroupAddAction>& Candidate) { return Candidate->GetDescription().ToString().Contains(DragPath); });
			if (!TestNotNull(TEXT("The menu offers Drag"), Action))
			{
				return;
			}

			FNiagaraEditorTestUtilities::TScopedDelegateCounter Restructures(Update->OnStructureChanged());
			Update->GetAddUtilities()->ExecuteAddAction(*Action, INDEX_NONE);
			TArray<UNiagaraNodeFunctionCall*> Modules = UpdateModules();
			const int32 AppendedIndex = Modules.IndexOfByPredicate([Drag](const UNiagaraNodeFunctionCall* Node) { return Node->FunctionScript == Drag; });
			TestEqual(TEXT("Appended, it lands just before the solver"), AppendedIndex, Modules.IndexOfByKey(SolverNode) - 1);
			TestEqual(TEXT("The update stack rebuilds once"), Restructures.Count, 1);

			const int32 AfterSolver = Modules.IndexOfByKey(SolverNode) + 1;
			Update->GetAddUtilities()->ExecuteAddAction(*Action, AfterSolver);
			Modules = UpdateModules();
			TestTrue(TEXT("At an index the user chose, it stays there"), Modules.IsValidIndex(AfterSolver) && Modules[AfterSolver]->FunctionScript == Drag);
		});

		It("The stack's add menu makes a new scratch pad module, places it natively and opens it for renaming, in one undo step", [this, UpdateModules]()
		{
			CreateModel();
			TArray<UNiagaraStackScriptItemGroup*> Groups;
			Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Groups, true);
			UNiagaraStackScriptItemGroup* const* UpdateGroup = Groups.FindByPredicate([](const UNiagaraStackScriptItemGroup* Group) { return Group->GetScriptUsage() == ENiagaraScriptUsage::ParticleUpdateScript; });
			if (UpdateGroup == nullptr || (*UpdateGroup)->GetAddUtilities() == nullptr)
			{
				AddError(TEXT("The open editor shows the particle update stack with its add menu"));
				return;
			}
			UNiagaraStackScriptItemGroup* Update = *UpdateGroup;
			TArray<TSharedRef<INiagaraStackItemGroupAddAction>> Actions;
			Update->GetAddUtilities()->GenerateAddActions(Actions);
			const TSharedRef<INiagaraStackItemGroupAddAction>* Action = Actions.FindByPredicate([](const TSharedRef<INiagaraStackItemGroupAddAction>& Candidate) { return Candidate->GetDisplayName().ToString() == TEXT("New Scratch Pad Module"); });
			if (!TestNotNull(TEXT("The menu offers a new scratch pad module of the system"), Action))
			{
				return;
			}

			const int32 NumModules = UpdateModules().Num();
			const int32 NumScratchPads = System->ScratchPadScripts.Num();
			const int32 QueueLength = GEditor->Trans->GetQueueLength();
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(OnModuleAdded());
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Restructures(Update->OnStructureChanged());
			TArray<FName> FocusedTabs;
			const FDelegateHandle FocusHandle = Model->OnRequestFocusTab().AddLambda([&FocusedTabs](FName TabName, bool) { FocusedTabs.Add(TabName); });
			Update->GetAddUtilities()->ExecuteAddAction(*Action, INDEX_NONE);
			Model->OnRequestFocusTab().Remove(FocusHandle);

			UNiagaraScript* ScratchPad = System->ScratchPadScripts.Num() == NumScratchPads + 1 ? System->ScratchPadScripts.Last().Get() : nullptr;
			if (!TestNotNull(TEXT("The menu makes a scratch pad of the system"), ScratchPad))
			{
				return;
			}
			TestTrue(TEXT("And places a call to it"), UpdateModules().Num() == NumModules + 1 && UpdateModules().Last()->FunctionScript == ScratchPad);
			TestEqual(TEXT("Through the native operation, which notifies once"), Added.Count, 1);
			TestEqual(TEXT("The update stack rebuilds once"), Restructures.Count, 1);
			const TSharedPtr<FNiagaraScratchPadScriptViewModel> Active = Model->GetScriptScratchPadViewModel()->GetActiveScriptViewModel();
			TestTrue(TEXT("The new scratch pad is open, waiting for its name"), Active.IsValid() && Active->GetOriginalScript() == ScratchPad && Active->GetIsPendingRename());
			TestTrue(TEXT("In the scratch pad tab"), FocusedTabs == TArray<FName>({ FNiagaraSystemToolkitModeBase::ScratchPadScriptsTabID }));
			TestEqual(TEXT("Making and placing it is one undo step"), GEditor->Trans->GetQueueLength(), QueueLength + 1);

			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestTrue(TEXT("Undo removes both the call and the scratch pad"), UpdateModules().Num() == NumModules && System->ScratchPadScripts.Num() == NumScratchPads);
			TestTrue(TEXT("Redo"), GEditor->RedoTransaction());
			TestTrue(TEXT("Redo brings both back"), UpdateModules().Num() == NumModules + 1 && System->ScratchPadScripts.Num() == NumScratchPads + 1);

			// Undo and redo rebuilt the stack, so the group is looked up again.
			Groups.Reset();
			Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Groups, true);
			UpdateGroup = Groups.FindByPredicate([](const UNiagaraStackScriptItemGroup* Group) { return Group->GetScriptUsage() == ENiagaraScriptUsage::ParticleUpdateScript; });
			if (UpdateGroup == nullptr || (*UpdateGroup)->GetAddUtilities() == nullptr)
			{
				AddError(TEXT("The open editor still shows the particle update stack with its add menu"));
				return;
			}
			Update = *UpdateGroup;
			Actions.Reset();
			Update->GetAddUtilities()->GenerateAddActions(Actions);
			const TSharedRef<INiagaraStackItemGroupAddAction>* LocalAction = Actions.FindByPredicate([](const TSharedRef<INiagaraStackItemGroupAddAction>& Candidate) { return Candidate->GetDisplayName().ToString() == TEXT("New Emitter Local Scratch Pad Module"); });
			if (!TestNotNull(TEXT("An emitter's stack also offers a new scratch pad module of the emitter's own"), LocalAction))
			{
				return;
			}
			Update->GetAddUtilities()->ExecuteAddAction(*LocalAction, INDEX_NONE);
			const UNiagaraScript* LocalScratchPad = UpdateModules().Num() == NumModules + 2 ? ToRawPtr(UpdateModules().Last()->FunctionScript) : nullptr;
			TestTrue(TEXT("Which the emitter owns rather than the system"), LocalScratchPad != nullptr && LocalScratchPad->GetTypedOuter<UNiagaraEmitter>() != nullptr && System->ScratchPadScripts.Num() == NumScratchPads + 1);
		});

		for (bool bShouldTransact : {true, false})
		{
			It(bShouldTransact ? "Joins an outer transaction" : "Opted out records in an outer transaction", [this, bShouldTransact, CreateOwnedModule, UpdateModules]()
			{
				UNiagaraScript* Script = CreateOwnedModule();
				const int32 NumModules = UpdateModules().Num();
				FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(OnModuleAdded());
				{
					const FScopedTransaction Outer(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "GroupedAdds", "Add modules"));
					TestNotNull(TEXT("The first add succeeds"), AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE, FAddModuleOptions(), bShouldTransact));
					TestNotNull(TEXT("The second add succeeds"), AddModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE, FAddModuleOptions(), bShouldTransact));
				}
				TestEqual(TEXT("Both are the outer transaction"), GEditor->Trans->GetQueueLength(), 1);
				TestEqual(TEXT("Each add notifies, inside it"), Added.CountInsideTransaction, 2);
				TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
				TestEqual(TEXT("Undo removes both"), UpdateModules().Num(), NumModules);
				TestTrue(TEXT("Redo"), GEditor->RedoTransaction());
				TestEqual(TEXT("Redo adds both"), UpdateModules().Num(), NumModules + 2);
			});
		}
	});

	Describe("AddSetParametersModule", [this]()
	{
		BeforeEach([this]()
		{
			GEditor->Trans->Reset(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "SetParametersSetup", "Set Parameters test setup"));
		});

		auto UpdateModules = [this]()
		{
			TArray<UNiagaraNodeFunctionCall*> Modules;
			FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Graph->FindOutputNode(ENiagaraScriptUsage::ParticleUpdateScript), Modules);
			return Modules;
		};
		auto MakeEntry = [](const FNiagaraTypeDefinition& Type, FName Name)
		{
			FSetParametersEntry Entry;
			Entry.Target = FNiagaraVariableBase(Type, Name);
			return Entry;
		};

		It("Adds a module writing its entries at an index and requests a compile, in a transaction undo and redo replay", [this, UpdateModules, MakeEntry]()
		{
			const FLinearColor Red(1.0f, 0.0f, 0.0f, 1.0f);
			TArray<FSetParametersEntry> Entries = { MakeEntry(FNiagaraTypeDefinition::GetColorDef(), "Particles.Color"), MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass") };
			Entries[0].Value = FNiagaraVariant(&Red, sizeof(Red));
			FString RedDefault;
			GetDefault<UEdGraphSchema_Niagara>()->TryGetPinDefaultValueFromNiagaraVariant(Entries[0].Target, Entries[0].Value, RedDefault);
			const int32 NumModules = UpdateModules().Num();
			System->KillAllActiveCompilations();

			UNiagaraNodeAssignment* Last = AddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), Entries, INDEX_NONE);
			if (!TestNotNull(TEXT("The add succeeds"), Last))
			{
				return;
			}
			TestTrue(TEXT("INDEX_NONE appends it"), UpdateModules().Num() == NumModules + 1 && UpdateModules().Last() == Last);
			TestTrue(TEXT("And requests a compile"), System->HasOutstandingCompilationRequests());
			if (TestEqual(TEXT("It writes each entry"), Last->NumTargets(), 2))
			{
				TestTrue(TEXT("In the order given"), Last->GetAssignmentTarget(0) == FNiagaraVariable(FNiagaraTypeDefinition::GetColorDef(), "Particles.Color") && Last->GetAssignmentTarget(1) == FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass"));
				TestTrue(TEXT("Holding the value given"), !RedDefault.IsEmpty() && Last->GetAssignmentDefaults()[0] == RedDefault);
				TestEqual(TEXT("And for no value the default the add menu gives the target"), Last->GetAssignmentDefaults()[1], FNiagaraConstants::GetAttributeDefaultValue(Entries[1].Target));
			}
			UNiagaraNodeAssignment* First = AddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles.SetParametersFirst") }, 0);
			TestTrue(TEXT("Inserting at 0 puts it first"), First != nullptr && UpdateModules().Num() == NumModules + 2 && UpdateModules()[0] == First);
			TestEqual(TEXT("Each add is a transaction"), GEditor->Trans->GetQueueLength(), 2);

			TestTrue(TEXT("Undo the insert"), GEditor->UndoTransaction());
			TestTrue(TEXT("Undo the append"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo leaves the stack as it was"), UpdateModules().Num(), NumModules);
			TestTrue(TEXT("Redo the append"), GEditor->RedoTransaction());
			const UNiagaraNodeAssignment* Redone = UpdateModules().Num() == NumModules + 1 ? Cast<UNiagaraNodeAssignment>(UpdateModules().Last()) : nullptr;
			TestTrue(TEXT("Redo brings it back with its entries"), Redone != nullptr && Redone->NumTargets() == 2 && Redone->GetAssignmentDefaults()[0] == RedDefault);
		});

		It("Adds an empty module for no entries, as the add menu makes one to fill in", [this, UpdateModules]()
		{
			const int32 NumModules = UpdateModules().Num();
			UNiagaraNodeAssignment* Empty = AddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), {}, INDEX_NONE);
			TestTrue(TEXT("The module is added, writing nothing"), Empty != nullptr && Empty->NumTargets() == 0 && UpdateModules().Num() == NumModules + 1);
		});

		It("Refuses before writing what CanAddSetParametersModule refuses, saying why", [this, UpdateModules, MakeEntry]()
		{
			const int32 NumModules = UpdateModules().Num();
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(OnModuleAdded());
			auto TestRefused = [this, &UpdateModules, &Added, NumModules](const TCHAR* What, const FNiagaraEmitterHandle& InEmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, TConstArrayView<FSetParametersEntry> Entries, int32 Index, const TCHAR* Needle)
			{
				FText Reason;
				TestFalse(FString::Printf(TEXT("%s: CanAddSetParametersModule refuses"), What), CanAddSetParametersModule(*System, InEmitterHandle, Usage, UsageId, Entries, Index, Reason));
				TestTrue(FString::Printf(TEXT("%s: says why, mentioning '%s': %s"), What, Needle, *Reason.ToString()), Reason.ToString().Contains(Needle));
				TestNull(FString::Printf(TEXT("%s: AddSetParametersModule refuses"), What), AddSetParametersModule(*System, InEmitterHandle, Usage, UsageId, Entries, Index));
				TestEqual(FString::Printf(TEXT("%s: adds nothing"), What), UpdateModules().Num(), NumModules);
				TestEqual(FString::Printf(TEXT("%s: records no transaction"), What), GEditor->Trans->GetQueueLength(), 0);
				TestEqual(FString::Printf(TEXT("%s: notifies nothing"), What), Added.Count, 0);
			};
			const TArray<FSetParametersEntry> Mass = { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass") };
			TestRefused(TEXT("An index past the end"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), Mass, NumModules + 1, TEXT("is outside the stack"));
			TestRefused(TEXT("A negative index other than INDEX_NONE"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), Mass, -2, TEXT("is outside the stack"));
			TestRefused(TEXT("A system stack with an emitter"), EmitterHandle(), ENiagaraScriptUsage::SystemSpawnScript, FGuid(), Mass, INDEX_NONE, TEXT("takes no emitter handle"));
			TestRefused(TEXT("An emitter stack without one"), FNiagaraEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), Mass, INDEX_NONE, TEXT("needs the emitter's handle"));
			TestRefused(TEXT("A simulation stage the emitter does not have"), EmitterHandle(), ENiagaraScriptUsage::ParticleSimulationStageScript, FGuid::NewGuid(), Mass, INDEX_NONE, TEXT("has no"));
			TestRefused(TEXT("A target without a namespace"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Mass") }, INDEX_NONE, TEXT("with its namespace"));
			TestRefused(TEXT("A target without a type"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition(), "Particles.Mass") }, INDEX_NONE, TEXT("needs a concrete type"));
			TestRefused(TEXT("A target written twice"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { Mass[0], Mass[0] }, INDEX_NONE, TEXT("more than once"));

			const float One = 1.0f;
			FSetParametersEntry FloatForColor = MakeEntry(FNiagaraTypeDefinition::GetColorDef(), "Particles.Color");
			FloatForColor.Value = FNiagaraVariant(&One, sizeof(One));
			TestRefused(TEXT("A value of another type"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { FloatForColor }, INDEX_NONE, TEXT("the parameter's type"));
			FSetParametersEntry ObjectValue = MakeEntry(FNiagaraTypeDefinition(UObject::StaticClass()), "Emitter.SetParametersObject");
			ObjectValue.Value = FNiagaraVariant(TObjectPtr<UObject>(System.Get()));
			TestRefused(TEXT("An object value"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { ObjectValue }, INDEX_NONE, TEXT("object value"));
			TestRefused(TEXT("A target with an empty namespace"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles..Mass") }, INDEX_NONE, TEXT("with its namespace"));
			const int32 Undeclared = 12345;
			FSetParametersEntry UndeclaredEnum = MakeEntry(FNiagaraTypeDefinition(StaticEnum<ENiagaraExecutionState>()), "Emitter.SetParametersEnum");
			UndeclaredEnum.Value = FNiagaraVariant(&Undeclared, sizeof(Undeclared));
			TestRefused(TEXT("An enum value the enum does not declare"), EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { UndeclaredEnum }, INDEX_NONE, TEXT("declares"));
		});

		It("Takes a value for a static target", [this, MakeEntry]()
		{
			const FNiagaraBool True(true);
			FSetParametersEntry Entry = MakeEntry(FNiagaraTypeDefinition::GetBoolDef().ToStaticDef(), "Emitter.SetParametersStatic");
			Entry.Value = FNiagaraVariant(&True, sizeof(True));
			FText Reason;
			TestTrue(FString::Printf(TEXT("The value is accepted: %s"), *Reason.ToString()), CanAddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::EmitterUpdateScript, FGuid(), { Entry }, INDEX_NONE, Reason));
			UNiagaraNodeAssignment* Added = AddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::EmitterUpdateScript, FGuid(), { Entry }, INDEX_NONE);
			TestTrue(TEXT("And held by the module"), Added != nullptr && Added->NumTargets() == 1 && Added->GetAssignmentDefaults()[0] == TEXT("true"));
		});

		It("Copies a data interface value into the module's input", [this, MakeEntry]()
		{
			UNiagaraDataInterfaceCurve* Source = NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage());
			Source->Curve.AddKey(0.0f, 5.0f);
			FSetParametersEntry Entry = MakeEntry(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), "Emitter.SetParametersCurve");
			Entry.Value = FNiagaraVariant(Source);
			UNiagaraNodeAssignment* Added = AddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::EmitterUpdateScript, FGuid(), { Entry }, INDEX_NONE);
			if (!TestNotNull(TEXT("The add succeeds"), Added))
			{
				return;
			}
			TArray<UNiagaraNodeInput*> Inputs;
			Graph->GetNodesOfClass<UNiagaraNodeInput>(Inputs);
			const TArray<UNiagaraNodeInput*> Curves = Inputs.FilterByPredicate([](const UNiagaraNodeInput* Input) { return Cast<UNiagaraDataInterfaceCurve>(Input->GetDataInterface()) != nullptr; });
			if (TestEqual(TEXT("The module has one curve input"), Curves.Num(), 1))
			{
				const UNiagaraDataInterfaceCurve* Copy = CastChecked<UNiagaraDataInterfaceCurve>(Curves[0]->GetDataInterface());
				TestTrue(TEXT("A copy of the value, owned by the graph"), Copy != Source && Copy->Curve == Source->Curve && Copy->IsIn(Graph));
			}
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			Inputs.Reset();
			Graph->GetNodesOfClass<UNiagaraNodeInput>(Inputs);
			TestFalse(TEXT("Undo removes the input with the module"), Inputs.ContainsByPredicate([](const UNiagaraNodeInput* Input) { return Cast<UNiagaraDataInterfaceCurve>(Input->GetDataInterface()) != nullptr; }));
		});

		It("Notifies once inside its transaction, and requests no compile when told not to", [this, MakeEntry]()
		{
			System->KillAllActiveCompilations();
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(OnModuleAdded());
			FAddSetParametersModuleOptions Options;
			Options.bRequestCompile = false;
			UNiagaraNodeAssignment* ModuleNode = AddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass") }, INDEX_NONE, Options);
			TestNotNull(TEXT("The add succeeds"), ModuleNode);
			TestEqual(TEXT("Adding notifies once"), Added.Count, 1);
			TestEqual(TEXT("Inside its transaction"), Added.CountInsideTransaction, 1);
			TestTrue(TEXT("For the system and the module"), Added.LastArguments.IsSet() && Added.LastArguments->Get<0>() == System.Get() && Added.LastArguments->Get<1>() == ModuleNode);
			TestFalse(TEXT("No compile is requested"), System->HasOutstandingCompilationRequests());
		});

		It("The stack's add menu adds Set Parameters through the native operation, refreshing its stack once and leaving the compile to Auto Compile", [this, UpdateModules]()
		{
			CreateModel();
			TArray<UNiagaraStackScriptItemGroup*> Groups;
			Model->GetEmitterHandleViewModelById(EmitterId)->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(Groups, true);
			UNiagaraStackScriptItemGroup* const* UpdateGroup = Groups.FindByPredicate([](const UNiagaraStackScriptItemGroup* Group) { return Group->GetScriptUsage() == ENiagaraScriptUsage::ParticleUpdateScript; });
			if (UpdateGroup == nullptr || (*UpdateGroup)->GetAddUtilities() == nullptr)
			{
				AddError(TEXT("The open editor shows the particle update stack with its add menu"));
				return;
			}
			UNiagaraStackScriptItemGroup* Update = *UpdateGroup;
			TArray<TSharedRef<INiagaraStackItemGroupAddAction>> Actions;
			Update->GetAddUtilities()->GenerateAddActions(Actions);
			const TSharedRef<INiagaraStackItemGroupAddAction>* EmptyAction = Actions.FindByPredicate([](const TSharedRef<INiagaraStackItemGroupAddAction>& Candidate) { return Candidate->GetDisplayName().ToString() == TEXT("Set new or existing parameter directly"); });
			if (!TestNotNull(TEXT("The menu offers an empty Set Parameters module"), EmptyAction))
			{
				return;
			}

			const int32 NumModules = UpdateModules().Num();
			const int32 QueueLength = GEditor->Trans->GetQueueLength();
			System->KillAllActiveCompilations();
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(OnModuleAdded());
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Restructures(Update->OnStructureChanged());
			Update->GetAddUtilities()->ExecuteAddAction(*EmptyAction, INDEX_NONE);
			const UNiagaraNodeAssignment* Empty = UpdateModules().Num() == NumModules + 1 ? Cast<UNiagaraNodeAssignment>(UpdateModules().Last()) : nullptr;
			TestTrue(TEXT("The menu adds a Set Parameters module to fill in"), Empty != nullptr && Empty->NumTargets() == 0);
			TestEqual(TEXT("Through the native operation, which notifies once"), Added.Count, 1);
			TestEqual(TEXT("The update stack rebuilds once, not again when the menu's add returns"), Restructures.Count, 1);
			TestEqual(TEXT("In one undo step"), GEditor->Trans->GetQueueLength(), QueueLength + 1);
			TestFalse(TEXT("With Auto Compile off, nothing requests a compile"), System->HasOutstandingCompilationRequests());

			Update->GetAddUtilities()->ExecuteAddAction(*EmptyAction, 0);
			TestTrue(TEXT("At an index the user chose, it lands there"), UpdateModules().Num() == NumModules + 2 && UpdateModules()[0] != Empty && UpdateModules()[0]->IsA<UNiagaraNodeAssignment>());
			TestEqual(TEXT("Also through the native operation"), Added.Count, 2);
		});

		for (bool bShouldTransact : {true, false})
		{
			It(bShouldTransact ? "Joins an outer transaction" : "Opted out records in an outer transaction", [this, bShouldTransact, UpdateModules, MakeEntry]()
			{
				const int32 NumModules = UpdateModules().Num();
				FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(OnModuleAdded());
				{
					const FScopedTransaction Outer(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "GroupedSetParameters", "Add Set Parameters modules"));
					TestNotNull(TEXT("The first add succeeds"), AddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass") }, INDEX_NONE, FAddSetParametersModuleOptions(), bShouldTransact));
					TestNotNull(TEXT("The second add succeeds"), AddSetParametersModule(*System, EmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition::GetColorDef(), "Particles.Color") }, INDEX_NONE, FAddSetParametersModuleOptions(), bShouldTransact));
				}
				TestEqual(TEXT("Both are the outer transaction"), GEditor->Trans->GetQueueLength(), 1);
				TestEqual(TEXT("Each add notifies, inside it"), Added.CountInsideTransaction, 2);
				TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
				TestEqual(TEXT("Undo removes both"), UpdateModules().Num(), NumModules);
				TestTrue(TEXT("Redo"), GEditor->RedoTransaction());
				TestEqual(TEXT("Redo adds both"), UpdateModules().Num(), NumModules + 2);
			});
		}
	});
}

#endif
