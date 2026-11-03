// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "AssetOperations/NiagaraGraphAssetOperations.h"
#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraModuleAssetOperations.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraCurveSelectionViewModel.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraStackModuleItem.h"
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
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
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
	TArray<UObject*> RemovedDataInterfaces;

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
	Options.bIsReadOnly = bReadOnly;
	Options.bIsForDataProcessingOnly = bProcessingOnly;
	Model = MakeShared<FNiagaraSystemViewModel>();
	Model->Initialize(*System, Options);
	Graph = CastChecked<UNiagaraScriptSource>(System->GetEmitterHandles()[0].GetEmitterData()->GraphSource)->NodeGraph;
	Output = Graph->FindOutputNode(ENiagaraScriptUsage::EmitterSpawnScript);
	Module = CastChecked<UNiagaraNodeAssignment>(&FindModuleItem(ModuleId)->GetModuleNode());
	PreviousModule = CastChecked<UNiagaraNodeAssignment>(&FindModuleItem(PreviousId)->GetModuleNode());
	NextModule = CastChecked<UNiagaraNodeAssignment>(&FindModuleItem(NextId)->GetModuleNode());
	Transactions->Reset(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "FixtureReady", "Module test fixture ready"));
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
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();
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
		Transactions->Reset(NSLOCTEXT("NiagaraModuleAssetOperationsTests", "FixtureReady", "Module test fixture ready"));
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
			RemovedDataInterfaces = RemovedObjects;
		});
	});

	AfterEach([this]()
	{
		OnModuleEnabledChanged().Remove(EnabledDelegateHandle);
		OnModuleRemoved().Remove(RemovedDelegateHandle);
		RemovedDataInterfaces.Reset();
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
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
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
		TestEqual(TEXT("Standalone enable records one transaction"), Transactions->GetQueueLength(), 1);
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
		TestEqual(TEXT("Same-value enable retains its transaction"), Transactions->GetQueueLength(), 2);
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

		TestTrue(TEXT("Native removal succeeds"), RemoveModule(*System, EmitterId, *Module));
		TestTrue(TEXT("Stack reconnects its neighbors"), GetModuleOrder() == RemovedOrder);
		TestFalse(TEXT("Module is removed from the graph"), Graph->Nodes.Contains(Module));
		TestFalse(TEXT("Parameter input is removed"), Graph->Nodes.Contains(ParameterInput));
		TestFalse(TEXT("Attribute input is removed"), Graph->Nodes.Contains(AttributeInput));
		TestTrue(TEXT("Unrelated input is preserved"), Graph->Nodes.Contains(UnrelatedInput));
		TestTrue(TEXT("Only parameter DIs are reported"), RemovedDataInterfaces == TArray<UObject*>{ParameterInput->GetDataInterface()});
		FNiagaraStackGraphUtilities::CleanUpStaleRapidIterationParameters(*Script, Emitter);
		TestEqual(TEXT("Stale rapid parameter is cleaned up"), Script->RapidIterationParameters.IndexOf(RapidParameter), INDEX_NONE);
		TestEqual(TEXT("Standalone removal records one transaction"), Transactions->GetQueueLength(), 1);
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
				TestTrue(TEXT("Grouped removal succeeds"), RemoveModule(*System, EmitterId, *Module, bShouldTransact));
			}
			TestEqual(TEXT("Both edits form one undo entry"), Transactions->GetQueueLength(), 1);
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
			TestTrue(TEXT("Removal inside a system transaction succeeds"), RemoveModule(*System, EmitterId, *Module, false));
		}
		TestTrue(TEXT("Undo system removal succeeds"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo leaves handle views on the live handles"), HandlesAreLive());
		TestTrue(TEXT("Redo system removal succeeds"), GEditor->RedoTransaction());
		TestTrue(TEXT("Redo leaves handle views on the live handles"), HandlesAreLive());
		Model->GetCurveSelectionViewModel()->Refresh();
		Model->Tick(0.0f);
	});

	It("Opted out direct mutations create no transaction", [this]()
	{
		SetModuleEnabled(*PreviousModule, false, false);
		TestTrue(TEXT("Opted out removal succeeds"), RemoveModule(*System, EmitterId, *Module, false));
		TestEqual(TEXT("Enable mutation is applied"), PreviousModule->GetDesiredEnabledState(), ENodeEnabledState::Disabled);
		TestFalse(TEXT("Removal mutation is applied"), Graph->Nodes.Contains(Module));
		TestEqual(TEXT("Neither mutation creates a transaction"), Transactions->GetQueueLength(), 0);
		TestFalse(TEXT("Opted out notification stays outside a transaction"), bNotificationInsideTransaction);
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
			TestEqual(TEXT("Enable transaction respects read only policy"), Transactions->GetQueueLength(), bReadOnly ? 0 : 1);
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
			TestEqual(TEXT("Removed curve notification refreshes curve selection"), bCurveSelectionRefreshed, !bReadOnly);
			if (!bReadOnly)
			{
				TestEqual(TEXT("Delete joins its enclosing transaction"), Transactions->GetQueueLength(), 2);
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

		TestTrue(TEXT("Native removal with live views succeeds"), RemoveModule(*System, EmitterId, *Module));
		TestEqual(TEXT("Matching item forwards removal once"), ItemNotifications, 1);
		TestEqual(TEXT("Unrelated item does not forward removal"), NeighborNotifications, 0);
		TestEqual(TEXT("System handles removed curves once despite multiple stack items"), CurveRefreshes, 1);
		TestFalse(TEXT("Item remains live until deferred refresh"), Item->IsFinalized());
		Item->OnModifiedGroupItems().Remove(ItemHandle);
		Neighbor->OnModifiedGroupItems().Remove(NeighborHandle);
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
		TestTrue(TEXT("Cleaned model unbinds global removal"), !OnModuleRemoved().IsBoundToObject(Model.Get()));
		TestTrue(TEXT("Removal succeeds after matching view cleanup"), RemoveModule(*System, EmitterId, *Module));
		TestEqual(TEXT("Other asset's view ignores removal"), OtherCurveRefreshes, 0);
		OtherCurves->OnRefreshed().Remove(OtherHandle);
		OtherModel->Cleanup();
		OtherSystem->KillAllActiveCompilations();
		Model.Reset();
	});

	It("Direct stack deletion retains its caller owned transaction policy", [this]()
	{
		CreateModel();
		UNiagaraStackModuleItem* Item = FindModuleItem(Module->NodeGuid);
		if (!Item)
		{
			return;
		}
		Item->Delete();
		TestFalse(TEXT("Direct caller removes the module"), Graph->Nodes.Contains(Module));
		TestEqual(TEXT("Direct caller creates no transaction"), Transactions->GetQueueLength(), 0);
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
}

#endif
