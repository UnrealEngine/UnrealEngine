// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "AssetOperations/NiagaraGraphAssetOperations.h"
#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraHandleConversions.h"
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
#include "NiagaraAssetOperationsTestUtilities.h"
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
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "StructUtils/StructView.h"
#include "UObject/StrongObjectPtr.h"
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


BEGIN_DEFINE_SPEC(FNiagaraModuleAssetOperationsSpec, "Niagara.Editor.AssetOperations.Modules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> BaseEmitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TSharedPtr<FNiagaraSystemViewModel> Model;
	UNiagaraGraph* Graph = nullptr;
	UNiagaraNodeOutput* Output = nullptr;
	UNiagaraNodeAssignment* Module = nullptr;
	/** Made while Module is in its stack, as a removed module's node gives no handle. */
	FNiagaraScriptCallHandle ModuleHandle;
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

	const FNiagaraEmitterHandle& GetEmitterHandle() const { return System->GetEmitterHandles()[0]; }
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
	ModuleHandle = NiagaraAssetOperationsTests::CallOf(*System, *Module);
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
	using namespace NiagaraAssetOperationsTests;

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
		ModuleHandle = CallOf(*System, *Module);
		NextModule = AddAssignment(*Output, "Emitter.AfterValue");
		GlobalEnabledNotifications = 0;
		GlobalRemovalNotifications = 0;
		bNotificationInsideTransaction = false;
		EnabledDelegateHandle = OnModuleEnabledChanged().AddLambda([this](UNiagaraSystem& OwningSystem, const FNiagaraScriptCallHandle& ChangedModule)
		{
			++GlobalEnabledNotifications;
			TestTrue(TEXT("The enabled change identifies its system"), &OwningSystem == System.Get());
			bNotificationInsideTransaction = GEditor->IsTransactionActive();
		});
		RemovedDelegateHandle = OnModuleRemoved().AddLambda(
			[this](UNiagaraSystem& OwningSystem, const FNiagaraScriptCallHandle& RemovedModule, const TArray<UObject*>& RemovedObjects)
		{
			++GlobalRemovalNotifications;
			bNotificationInsideTransaction = GEditor->IsTransactionActive();
			TestTrue(TEXT("Removal identifies its system"), &OwningSystem == System.Get());
			TestTrue(TEXT("Removal identifies its module"), ModuleHandle.IsValid() && RemovedModule == ModuleHandle);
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
		SetModuleEnabled(*System, CallOf(*System, *Module), false);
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
		SetModuleEnabled(*System, CallOf(*System, *Module), false);
		UE::Niagara::AssetOperations::OnGraphChanged().Remove(Handle);
		TestEqual(TEXT("Same-value enable still notifies"), RecompileNotifications, 1);
		TestEqual(TEXT("Repeated setter also publishes its operation"), GlobalEnabledNotifications, 2);
		SetModuleEnabled(*System, CallOf(*System, *Module), true);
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

		TestTrue(TEXT("Native removal succeeds"), RemoveModule(*System, CallOf(*System, *Module)));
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
				SetModuleEnabled(*System, CallOf(*System, *PreviousModule), false, bShouldTransact);
				TestTrue(TEXT("Grouped removal succeeds"), RemoveModule(*System, CallOf(*System, *Module), bShouldTransact));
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
			TestTrue(TEXT("Removal inside a system transaction succeeds"), RemoveModule(*System, CallOf(*System, *Module), false));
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
			TestFalse(TEXT("Native parent context identifies inherited module"), CanMoveAndDeleteModule(*System, CallOf(*System, Inherited->GetModuleNode()), Parent));
			TestEqual(TEXT("Caller selects the expected inherited eligibility"), Inherited->CanMoveAndDelete(), bProcessingOnly);
			TestEqual(TEXT("Native predicate agrees with selected context"),
				CanMoveAndDeleteModule(*System, CallOf(*System, Inherited->GetModuleNode()), Context), Inherited->CanMoveAndDelete());
			TestEqual(TEXT("Cached eligibility is stable"), Inherited->CanMoveAndDelete(), bProcessingOnly);
			TestTrue(TEXT("Locally added module is eligible"), Local->CanMoveAndDelete());
			TestTrue(TEXT("Native local eligibility agrees"), CanMoveAndDeleteModule(*System, CallOf(*System, *Module), Context));
			TestTrue(TEXT("System module is eligible"), SystemItem->CanMoveAndDelete());
			TestTrue(TEXT("Native system eligibility agrees"), CanMoveAndDeleteModule(*System, CallOf(*System, *SystemModule), FVersionedNiagaraEmitter()));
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

		SetModuleEnabled(*System, CallOf(*System, *Module), false);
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
		const int32 NotificationsBefore = GlobalEnabledNotifications;
		SetModuleEnabled(*System, CallOf(*System, Item->GetModuleNode()), true);
		TestEqual(TEXT("The enable ran"), GlobalEnabledNotifications, NotificationsBefore + 1);
		TestEqual(TEXT("Finalized item receives no operation callback"), Refreshes, 0);
		Item->OnRequestFullRefreshDeferred().Remove(FinalizedHandle);
	});

	It("Native enable leaves the views of a copy of the system alone", [this]()
	{
		CreateModel();
		// A copy keeps the emitter and node ids its handles are made of, so only the system tells its modules from the original's.
		const TStrongObjectPtr<UNiagaraSystem> Copy(DuplicateObject<UNiagaraSystem>(System.Get(), GetTransientPackage()));
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Options.MessageLogGuid = FGuid::NewGuid();
		const TSharedRef<FNiagaraSystemViewModel> CopyModel = MakeShared<FNiagaraSystemViewModel>();
		CopyModel->Initialize(*Copy, Options);
		ON_SCOPE_EXIT
		{
			Copy->KillAllActiveCompilations();
			CopyModel->Cleanup();
		};

		TArray<UNiagaraStackModuleItem*> CopyItems;
		for (const TSharedRef<FNiagaraEmitterHandleViewModel>& HandleViewModel : CopyModel->GetEmitterHandleViewModels())
		{
			HandleViewModel->GetEmitterStackViewModel()->GetRootEntry()->GetUnfilteredChildrenOfType(CopyItems, true);
		}

		UNiagaraStackModuleItem* const* CopyItem = CopyItems.FindByPredicate([this](const UNiagaraStackModuleItem* Candidate) { return Candidate->GetModuleNode().NodeGuid == Module->NodeGuid; });
		if (!TestNotNull(TEXT("The copy shows the module"), CopyItem))
		{
			return;
		}

		TestTrue(TEXT("The copy's module has the handle of the original's"), CallOf(*Copy, (*CopyItem)->GetModuleNode()) == ModuleHandle);
		UNiagaraStackModuleItem* Item = FindModuleItem(Module->NodeGuid);
		int32 Refreshes = 0;
		int32 CopyRefreshes = 0;
		const FDelegateHandle ItemHandle = Item->OnRequestFullRefreshDeferred().AddLambda([&Refreshes]() { ++Refreshes; });
		const FDelegateHandle CopyHandle = (*CopyItem)->OnRequestFullRefreshDeferred().AddLambda([&CopyRefreshes]() { ++CopyRefreshes; });
		SetModuleEnabled(*System, ModuleHandle, false);
		TestEqual(TEXT("The original's view requests one refresh"), Refreshes, 1);
		TestEqual(TEXT("The copy's view requests none"), CopyRefreshes, 0);
		TestTrue(TEXT("The copy's module stays enabled"), (*CopyItem)->GetIsEnabled());
		Item->OnRequestFullRefreshDeferred().Remove(ItemHandle);
		(*CopyItem)->OnRequestFullRefreshDeferred().Remove(CopyHandle);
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

		TestTrue(TEXT("Native removal with live views succeeds"), RemoveModule(*System, CallOf(*System, *Module)));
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
		TestTrue(TEXT("Removal succeeds after matching view cleanup"), RemoveModule(*System, CallOf(*System, *Module)));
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
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, CallOf(*System, *Write)));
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
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, CallOf(*System, *Write)));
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
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, CallOf(*System, *Write)));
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
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, CallOf(*System, *Write)));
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
			TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, CallOf(*System, *Write)));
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
			OnParameterUsersRemoved().Broadcast(*System, GetEmitterHandle(), { RemovalColor });
			Named->Tick();
			Other->Tick();
			TestEqual(TEXT("A particle parameter refreshes the named emitter's stack"), NamedRefreshes, 1);
			TestEqual(TEXT("A particle parameter leaves the other emitter's stack alone"), OtherRefreshes, 0);
			OnParameterUsersRemoved().Broadcast(*System, GetEmitterHandle(), { FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName("User.RemovalValue")) });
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
		TestTrue(TEXT("Removal succeeds"), RemoveModule(*System, CallOf(*System, *Module)));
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
			UNiagaraNodeFunctionCall* First = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, 0));
			TestTrue(TEXT("Inserting at 0 puts it first"), First != nullptr && UpdateModules().Num() == NumModules + 1 && UpdateModules()[0] == First);
			TestTrue(TEXT("And requests a compile"), System->HasOutstandingCompilationRequests());
			UNiagaraNodeFunctionCall* Last = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE));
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
				TestFalse(FString::Printf(TEXT("%s: CanAddModule refuses"), What), CanAddModule(*System, StackOf(InEmitterHandle, Usage, UsageId), InScript, Index, Reason));
				TestFalse(FString::Printf(TEXT("%s: says why"), What), Reason.IsEmpty());
				TestNull(FString::Printf(TEXT("%s: AddModule refuses"), What), NodeOf(*System, AddModule(*System, StackOf(InEmitterHandle, Usage, UsageId), InScript, Index)));
				TestEqual(FString::Printf(TEXT("%s: adds nothing"), What), UpdateModules().Num(), NumModules);
				TestEqual(FString::Printf(TEXT("%s: records no transaction"), What), GEditor->Trans->GetQueueLength(), 0);
			};
			TestRefused(TEXT("An index past the end"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, NumModules + 1);
			TestRefused(TEXT("A negative index other than INDEX_NONE"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, -2);
			TestRefused(TEXT("A stack the module does not support"), GetEmitterHandle(), ENiagaraScriptUsage::EmitterSpawnScript, FGuid(), *Script, INDEX_NONE);
			TestRefused(TEXT("A system stack with an emitter"), GetEmitterHandle(), ENiagaraScriptUsage::SystemSpawnScript, FGuid(), *Script, INDEX_NONE);
			TestRefused(TEXT("An emitter stack without one"), FNiagaraEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Script, INDEX_NONE);
			TestRefused(TEXT("A simulation stage the emitter does not have"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleSimulationStageScript, FGuid::NewGuid(), *Script, INDEX_NONE);
			TestRefused(TEXT("A script that is not a module"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *System->GetSystemSpawnScript(), INDEX_NONE);
			TestRefused(TEXT("A module neither an asset nor the system's scratch pad"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), *Unowned, INDEX_NONE);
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
			UNiagaraNodeFunctionCall* AddedModule = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid()), *ShapeLocation, INDEX_NONE, Options));
			TestTrue(TEXT("It calls the version asked for"), AddedModule != nullptr && AddedModule->SelectedScriptVersion == Other->VersionGuid);
			UNiagaraNodeFunctionCall* Exposed = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid()), *ShapeLocation, INDEX_NONE));
			TestTrue(TEXT("No version calls the exposed one"), Exposed != nullptr && Exposed->SelectedScriptVersion == ShapeLocation->GetExposedVersion().VersionGuid);

			FText Reason;
			TestFalse(TEXT("A version the script lacks is refused"), CanAddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid()), *ShapeLocation, INDEX_NONE, Reason, FGuid::NewGuid()));
			TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("has no version")));
			Options.Version = FGuid::NewGuid();
			const int32 QueueLength = GEditor->Trans->GetQueueLength();
			TestNull(TEXT("And not added"), NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid()), *ShapeLocation, INDEX_NONE, Options)));
			TestEqual(TEXT("Recording nothing"), GEditor->Trans->GetQueueLength(), QueueLength);
		});

		It("Names the call and gives it the node id asked for, refusing an id the graph has", [this, CreateOwnedModule]()
		{
			UNiagaraScript* Script = CreateOwnedModule();
			FAddModuleOptions Options;
			Options.CallName = TEXT("Recreated");
			Options.NodeId = FGuid::NewGuid();
			UNiagaraNodeFunctionCall* Added = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE, Options));
			if (!TestNotNull(TEXT("The module is added"), Added))
			{
				return;
			}
			TestEqual(TEXT("With the name asked for"), Added->GetFunctionName(), FString(TEXT("Recreated")));
			TestEqual(TEXT("And the node id"), Added->NodeGuid, Options.NodeId);

			FText Reason;
			TestFalse(TEXT("The same id again is refused"), CanAddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE, Reason, FGuid(), Options.NodeId));
			TestTrue(TEXT("Saying so"), Reason.ToString().Contains(TEXT("already used")));
			TestNull(TEXT("And not added"), NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE, Options)));

			FAddSetParametersModuleOptions SetOptions;
			SetOptions.CallName = TEXT("SetMass");
			SetOptions.NodeId = FGuid::NewGuid();
			FSetParametersEntry Mass;
			Mass.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass"));
			UNiagaraNodeAssignment* SetModule = Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), { Mass }, INDEX_NONE, SetOptions)));
			TestTrue(TEXT("A Set Parameters module takes them too"), SetModule != nullptr && SetModule->GetFunctionName() == TEXT("SetMass") && SetModule->NodeGuid == SetOptions.NodeId);
			SetOptions.NodeId = Options.NodeId;
			TestFalse(TEXT("And refuses a taken id"), CanAddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), { Mass }, INDEX_NONE, Reason, SetOptions.NodeId));
		});

		It("Refuses a version for a script without versions", [this, CreateOwnedModule]()
		{
			UNiagaraScript* Script = CreateOwnedModule();
			if (!TestFalse(TEXT("The test module has no versions"), Script->IsVersioningEnabled()))
			{
				return;
			}
			FText Reason;
			TestFalse(TEXT("A version is refused"), CanAddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE, Reason, FGuid::NewGuid()));
			TestTrue(TEXT("Saying it takes none"), Reason.ToString().Contains(TEXT("is not versioned")));
			TestTrue(TEXT("No version is accepted"), CanAddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE, Reason));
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
			UNiagaraNodeFunctionCall* AddedModule = EmitterScratchPad != nullptr ? NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *EmitterScratchPad, INDEX_NONE)) : nullptr;
			TestTrue(TEXT("The emitter's own scratch pad is added"), AddedModule != nullptr && UpdateModules().Num() == NumModules + 1 && AddedModule->FunctionScript == EmitterScratchPad);

			TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(BaseEmitter.Get()));
			FText Reason;
			TestFalse(TEXT("Another emitter's scratch pad is refused"), EmitterScratchPad != nullptr && CanAddModule(*OtherSystem, StackOf(OtherSystem->GetEmitterHandles()[0], ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *EmitterScratchPad, INDEX_NONE, Reason));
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
			TestFalse(TEXT("With a parent, it is refused"), CanAddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *ParentScratchPad, INDEX_NONE, Reason));

			EmitterData->RemoveParent();
			const int32 NumModules = UpdateModules().Num();
			UNiagaraNodeFunctionCall* AddedModule = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *ParentScratchPad, INDEX_NONE));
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

			UNiagaraNodeFunctionCall* ModuleNode = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE));
			TestNotNull(TEXT("The add succeeds"), ModuleNode);
			TestEqual(TEXT("Adding notifies once"), Added.Count, 1);
			TestEqual(TEXT("Inside its transaction"), Added.CountInsideTransaction, 1);
			TestTrue(TEXT("For the system and the module"), Added.LastArguments.IsSet() && Added.LastArguments->Get<0>() == System.Get() && ModuleNode != nullptr && Added.LastArguments->Get<1>() == CallOf(*System, *ModuleNode));
			TArray<UNiagaraStackModuleItem*> UpdateItems;
			Update->GetUnfilteredChildrenOfType(UpdateItems);
			TestTrue(TEXT("The open update stack lists it when the add returns"), UpdateItems.ContainsByPredicate([ModuleNode](const UNiagaraStackModuleItem* Item) { return &Item->GetModuleNode() == ModuleNode; }));
			TestEqual(TEXT("The spawn stack, in the same graph, is not rebuilt"), SpawnRestructures.Count, 0);

			TestNull(TEXT("A refused add"), NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::EmitterSpawnScript, FGuid()), *Script, INDEX_NONE)));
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
			UNiagaraNodeFunctionCall* Provided = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Provider, INDEX_NONE));

			FAddModuleOptions Fixup;
			Fixup.bFixupIndexForDependencies = true;
			UNiagaraNodeFunctionCall* Moved = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Dependent, INDEX_NONE, Fixup));
			const TArray<UNiagaraNodeFunctionCall*> Modules = UpdateModules();
			TestTrue(TEXT("Appended, it runs just before the module its dependency must follow"), Provided != nullptr && Moved != nullptr && Modules.IndexOfByKey(Moved) == Modules.IndexOfByKey(Provided) - 1);
			UNiagaraNodeFunctionCall* Kept = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Dependent, INDEX_NONE));
			TestTrue(TEXT("Without the option, it stays where asked"), Kept != nullptr && UpdateModules().Last() == Kept);
		});

		It("Requests no compile when told not to, for an editor that compiles on its own setting", [this, CreateOwnedModule]()
		{
			UNiagaraScript* Script = CreateOwnedModule();
			System->KillAllActiveCompilations();
			FAddModuleOptions Options;
			Options.bRequestCompile = false;
			TestNotNull(TEXT("The add succeeds"), NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE, Options)));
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
			UNiagaraNodeFunctionCall* SolverNode = NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Solver, INDEX_NONE));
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
					TestNotNull(TEXT("The first add succeeds"), NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE, FAddModuleOptions(), bShouldTransact)));
					TestNotNull(TEXT("The second add succeeds"), NodeOf(*System, AddModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), *Script, INDEX_NONE, FAddModuleOptions(), bShouldTransact)));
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

			UNiagaraNodeAssignment* Last = Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), Entries, INDEX_NONE)));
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
			UNiagaraNodeAssignment* First = Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles.SetParametersFirst") }, 0)));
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
			UNiagaraNodeAssignment* Empty = Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), {}, INDEX_NONE)));
			TestTrue(TEXT("The module is added, writing nothing"), Empty != nullptr && Empty->NumTargets() == 0 && UpdateModules().Num() == NumModules + 1);
		});

		It("Refuses before writing what CanAddSetParametersModule refuses, saying why", [this, UpdateModules, MakeEntry]()
		{
			const int32 NumModules = UpdateModules().Num();
			FNiagaraEditorTestUtilities::TScopedDelegateCounter Added(OnModuleAdded());
			auto TestRefused = [this, &UpdateModules, &Added, NumModules](const TCHAR* What, const FNiagaraEmitterHandle& InEmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, TConstArrayView<FSetParametersEntry> Entries, int32 Index, const TCHAR* Needle)
			{
				FText Reason;
				TestFalse(FString::Printf(TEXT("%s: CanAddSetParametersModule refuses"), What), CanAddSetParametersModule(*System, StackOf(InEmitterHandle, Usage, UsageId), Entries, Index, Reason));
				TestTrue(FString::Printf(TEXT("%s: says why, mentioning '%s': %s"), What, Needle, *Reason.ToString()), Reason.ToString().Contains(Needle));
				TestNull(FString::Printf(TEXT("%s: AddSetParametersModule refuses"), What), Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(InEmitterHandle, Usage, UsageId), Entries, Index))));
				TestEqual(FString::Printf(TEXT("%s: adds nothing"), What), UpdateModules().Num(), NumModules);
				TestEqual(FString::Printf(TEXT("%s: records no transaction"), What), GEditor->Trans->GetQueueLength(), 0);
				TestEqual(FString::Printf(TEXT("%s: notifies nothing"), What), Added.Count, 0);
			};
			const TArray<FSetParametersEntry> Mass = { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass") };
			TestRefused(TEXT("An index past the end"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), Mass, NumModules + 1, TEXT("is outside the stack"));
			TestRefused(TEXT("A negative index other than INDEX_NONE"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), Mass, -2, TEXT("is outside the stack"));
			TestRefused(TEXT("A system stack with an emitter"), GetEmitterHandle(), ENiagaraScriptUsage::SystemSpawnScript, FGuid(), Mass, INDEX_NONE, TEXT("names no stack"));
			TestRefused(TEXT("An emitter stack without one"), FNiagaraEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), Mass, INDEX_NONE, TEXT("names no stack"));
			TestRefused(TEXT("A simulation stage the emitter does not have"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleSimulationStageScript, FGuid::NewGuid(), Mass, INDEX_NONE, TEXT("has no"));
			TestRefused(TEXT("A target without a namespace"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Mass") }, INDEX_NONE, TEXT("with its namespace"));
			TestRefused(TEXT("A target without a type"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition(), "Particles.Mass") }, INDEX_NONE, TEXT("needs a concrete type"));
			TestRefused(TEXT("A target written twice"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { Mass[0], Mass[0] }, INDEX_NONE, TEXT("more than once"));

			const float One = 1.0f;
			FSetParametersEntry FloatForColor = MakeEntry(FNiagaraTypeDefinition::GetColorDef(), "Particles.Color");
			FloatForColor.Value = FNiagaraVariant(&One, sizeof(One));
			TestRefused(TEXT("A value of another type"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { FloatForColor }, INDEX_NONE, TEXT("the parameter's type"));
			FSetParametersEntry ObjectValue = MakeEntry(FNiagaraTypeDefinition(UObject::StaticClass()), "Emitter.SetParametersObject");
			ObjectValue.Value = FNiagaraVariant(TObjectPtr<UObject>(System.Get()));
			TestRefused(TEXT("An object value"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { ObjectValue }, INDEX_NONE, TEXT("object value"));
			TestRefused(TEXT("A target with an empty namespace"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles..Mass") }, INDEX_NONE, TEXT("with its namespace"));
			const int32 Undeclared = 12345;
			FSetParametersEntry UndeclaredEnum = MakeEntry(FNiagaraTypeDefinition(StaticEnum<ENiagaraExecutionState>()), "Emitter.SetParametersEnum");
			UndeclaredEnum.Value = FNiagaraVariant(&Undeclared, sizeof(Undeclared));
			TestRefused(TEXT("An enum value the enum does not declare"), GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), { UndeclaredEnum }, INDEX_NONE, TEXT("declares"));
		});

		It("Takes a value for a static target", [this, MakeEntry]()
		{
			const FNiagaraBool True(true);
			FSetParametersEntry Entry = MakeEntry(FNiagaraTypeDefinition::GetBoolDef().ToStaticDef(), "Emitter.SetParametersStatic");
			Entry.Value = FNiagaraVariant(&True, sizeof(True));
			FText Reason;
			TestTrue(FString::Printf(TEXT("The value is accepted: %s"), *Reason.ToString()), CanAddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::EmitterUpdateScript, FGuid()), { Entry }, INDEX_NONE, Reason));
			UNiagaraNodeAssignment* Added = Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::EmitterUpdateScript, FGuid()), { Entry }, INDEX_NONE)));
			TestTrue(TEXT("And held by the module"), Added != nullptr && Added->NumTargets() == 1 && Added->GetAssignmentDefaults()[0] == TEXT("true"));
		});

		It("Copies a data interface value into the module's input", [this, MakeEntry]()
		{
			UNiagaraDataInterfaceCurve* Source = NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage());
			Source->Curve.AddKey(0.0f, 5.0f);
			FSetParametersEntry Entry = MakeEntry(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), "Emitter.SetParametersCurve");
			Entry.Value = FNiagaraVariant(Source);
			UNiagaraNodeAssignment* Added = Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::EmitterUpdateScript, FGuid()), { Entry }, INDEX_NONE)));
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
			UNiagaraNodeAssignment* ModuleNode = Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass") }, INDEX_NONE, Options)));
			TestNotNull(TEXT("The add succeeds"), ModuleNode);
			TestEqual(TEXT("Adding notifies once"), Added.Count, 1);
			TestEqual(TEXT("Inside its transaction"), Added.CountInsideTransaction, 1);
			TestTrue(TEXT("For the system and the module"), Added.LastArguments.IsSet() && Added.LastArguments->Get<0>() == System.Get() && ModuleNode != nullptr && Added.LastArguments->Get<1>() == CallOf(*System, *ModuleNode));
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
					TestNotNull(TEXT("The first add succeeds"), Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), { MakeEntry(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass") }, INDEX_NONE, FAddSetParametersModuleOptions(), bShouldTransact))));
					TestNotNull(TEXT("The second add succeeds"), Cast<UNiagaraNodeAssignment>(NodeOf(*System, AddSetParametersModule(*System, StackOf(GetEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()), { MakeEntry(FNiagaraTypeDefinition::GetColorDef(), "Particles.Color") }, INDEX_NONE, FAddSetParametersModuleOptions(), bShouldTransact))));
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraStackHandleValuesTest, "Niagara.Editor.AssetOperations.Stacks.RefusesMismatchedStackValues", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraStackHandleValuesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::AssetOperations;

	FGuid EmitterHandleId;
	const TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterHandleId));
	const FNiagaraEmitterHandle* Emitter = System.IsValid() ? System->GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Candidate)
	{
		return Candidate.GetId() == EmitterHandleId;
	}) : nullptr;
	if (Emitter == nullptr)
	{
		AddError(TEXT("The test system has an emitter"));
		return false;
	}

	TestFalse(TEXT("A default handle is invalid"), FNiagaraStackHandle().IsValid());
	TestFalse(TEXT("A system usage with an emitter is refused"), Private::MakeStackHandle(*Emitter, ENiagaraScriptUsage::SystemUpdateScript, FGuid()).IsValid());
	TestFalse(TEXT("An emitter usage without an emitter is refused"), Private::MakeStackHandle(FNiagaraEmitterHandle(), ENiagaraScriptUsage::ParticleUpdateScript, FGuid()).IsValid());
	TestFalse(TEXT("An id for a usage that has none is refused"), Private::MakeStackHandle(*Emitter, ENiagaraScriptUsage::ParticleUpdateScript, FGuid::NewGuid()).IsValid());
	TestFalse(TEXT("An event handler without an id is refused"), Private::MakeStackHandle(*Emitter, ENiagaraScriptUsage::ParticleEventScript, FGuid()).IsValid());
	TestFalse(TEXT("A usage that has no stack is refused"), Private::MakeStackHandle(*Emitter, ENiagaraScriptUsage::Module, FGuid()).IsValid());

	const FNiagaraStackHandle ParticleUpdate = Private::MakeStackHandle(*Emitter, ENiagaraScriptUsage::ParticleUpdateScript, FGuid());
	TestTrue(TEXT("Fitting values give the handle the factory gives"), ParticleUpdate.IsValid() && ParticleUpdate == FNiagaraStackHandle::ParticleUpdate(*Emitter));
	TestFalse(TEXT("A factory refuses an emitter that has no id"), FNiagaraStackHandle::ParticleUpdate(FNiagaraEmitterHandle()).IsValid());
	TestFalse(TEXT("A factory refuses an event handler that has no id"), FNiagaraStackHandle::EventHandler(*Emitter, FGuid()).IsValid());
	TestFalse(TEXT("A factory refuses a simulation stage that has no id"), FNiagaraStackHandle::SimulationStage(*Emitter, FGuid()).IsValid());
	TestTrue(TEXT("Interpolated spawning names the Particle Spawn stack"), Private::MakeStackHandle(*Emitter, ENiagaraScriptUsage::ParticleSpawnScriptInterpolated, FGuid()) == FNiagaraStackHandle::ParticleSpawn(*Emitter));
	TestTrue(TEXT("The system's own stacks need no emitter"), Private::MakeStackHandle(FNiagaraEmitterHandle(), ENiagaraScriptUsage::SystemSpawnScript, FGuid()) == FNiagaraStackHandle::SystemSpawn());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraStackListingTest, "Niagara.Editor.AssetOperations.Stacks.ListsStacksAndTheirModules", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraStackListingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::AssetOperations;

	FGuid EmitterHandleId;
	const TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterHandleId));
	const FNiagaraEmitterHandle* Emitter = System.IsValid() ? System->GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Candidate)
	{
		return Candidate.GetId() == EmitterHandleId;
	}) : nullptr;
	UNiagaraNodeOutput* Output = Emitter != nullptr ? FNiagaraEditorTestUtilities::FindTestOutputNode(*System, EmitterHandleId, ENiagaraScriptUsage::ParticleUpdateScript) : nullptr;
	if (Emitter == nullptr || Output == nullptr)
	{
		AddError(TEXT("The test system has an emitter with a particle update stack"));
		return false;
	}

	const TArray<FNiagaraStackHandle> SystemStacks = GetSystemStacks(*System);
	TestTrue(TEXT("A system has its spawn stack, then its update stack"), SystemStacks.Num() == 2 && SystemStacks[0] == FNiagaraStackHandle::SystemSpawn() && SystemStacks[1] == FNiagaraStackHandle::SystemUpdate());

	const TArray<FNiagaraStackHandle> EmitterStacks = GetEmitterStacks(*System, *Emitter);
	const TArray<FNiagaraStackHandle> FixedStacks = { FNiagaraStackHandle::EmitterSpawn(*Emitter), FNiagaraStackHandle::EmitterUpdate(*Emitter), FNiagaraStackHandle::ParticleSpawn(*Emitter), FNiagaraStackHandle::ParticleUpdate(*Emitter) };
	TestTrue(TEXT("An emitter's four fixed stacks come first, in execution order"), EmitterStacks.Num() >= 4 && TArray<FNiagaraStackHandle>(EmitterStacks.GetData(), 4) == FixedStacks);
	FGuid OtherEmitterHandleId;
	const TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(OtherEmitterHandleId));
	if (!OtherSystem.IsValid() || OtherSystem->GetEmitterHandles().IsEmpty())
	{
		AddError(TEXT("A second test system has an emitter"));
		return false;
	}
	TestTrue(TEXT("Another system's emitter has no stacks in this one"), GetEmitterStacks(*System, OtherSystem->GetEmitterHandles()[0]).IsEmpty());
	const FNiagaraStackHandle OtherParticleUpdate = FNiagaraStackHandle::ParticleUpdate(OtherSystem->GetEmitterHandles()[0]);
	FText OtherReason;
	TestTrue(TEXT("A stack of another system's emitter is a valid handle"), OtherParticleUpdate.IsValid());
	TestTrue(TEXT("It lists no modules in this system"), GetModules(*System, OtherParticleUpdate).IsEmpty());
	TestFalse(TEXT("It takes no Set Parameters module in this system"), CanAddSetParametersModule(*System, OtherParticleUpdate, TConstArrayView<FSetParametersEntry>(), INDEX_NONE, OtherReason));
	TestTrue(TEXT("The refusal names the missing emitter"), OtherReason.ToString().Contains(TEXT("does not have the emitter")));

	FSetParametersEntry Mass;
	Mass.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass");
	FSetParametersEntry Color;
	Color.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), "Particles.Color");
	const FNiagaraStackHandle ParticleUpdate = FNiagaraStackHandle::ParticleUpdate(*Emitter);
	const FNiagaraScriptCallHandle Last = AddSetParametersModule(*System, ParticleUpdate, { Mass }, INDEX_NONE);
	const FNiagaraScriptCallHandle First = AddSetParametersModule(*System, ParticleUpdate, { Color }, 0);

	TArray<UNiagaraNodeFunctionCall*> ModuleNodes;
	FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*Output, ModuleNodes);
	const TArray<FNiagaraScriptCallHandle> Modules = GetModules(*System, ParticleUpdate);
	TestTrue(TEXT("The added modules are listed where they were placed"), Modules.Num() >= 2 && First.IsValid() && Last.IsValid() && Modules[0] == First && Modules.Last() == Last);
	TestEqual(TEXT("Every module of the stack is listed"), Modules.Num(), ModuleNodes.Num());
	for (int32 Index = 0; Index < FMath::Min(Modules.Num(), ModuleNodes.Num()); ++Index)
	{
		TestTrue(TEXT("Modules are listed in execution order"), Private::FindScriptCall(*System, Modules[Index]) == ModuleNodes[Index]);
		TestTrue(TEXT("A listed call is a module"), Private::FindScriptCallKind(*System, Modules[Index]) == ENiagaraScriptCallKind::Module);
	}

	System->GetEmitterHandle(0).SetName(TEXT("RenamedEmitter"), *System);
	TestTrue(TEXT("The handle names the same stack after its emitter is renamed"), GetModules(*System, ParticleUpdate) == Modules);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraInvalidHandleTest, "Niagara.Editor.AssetOperations.Stacks.RefusesInvalidHandles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraInvalidHandleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::AssetOperations;

	FGuid EmitterHandleId;
	const TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterHandleId));
	if (!System.IsValid())
	{
		AddError(TEXT("The test system is created"));
		return false;
	}

	FText Reason;
	TestTrue(TEXT("An invalid stack handle lists no modules"), GetModules(*System, FNiagaraStackHandle()).IsEmpty());
	TestFalse(TEXT("An invalid stack handle takes no Set Parameters module"), CanAddSetParametersModule(*System, FNiagaraStackHandle(), TConstArrayView<FSetParametersEntry>(), INDEX_NONE, Reason));
	TestFalse(TEXT("The refusal says why"), Reason.IsEmpty());
	TestFalse(TEXT("An invalid module handle is not removed"), RemoveModule(*System, FNiagaraScriptCallHandle()));
	FSetParametersEntry Mass;
	Mass.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass");
	TestFalse(TEXT("An invalid module handle takes no entry"), CanAddSetParametersEntry(*System, FNiagaraScriptCallHandle(), Mass, Reason));
	TestFalse(TEXT("An invalid module handle gives up no entry"), CanRemoveSetParametersEntry(*System, FNiagaraScriptCallHandle(), Mass.Target, Reason));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRemovedModuleHandleTest, "Niagara.Editor.AssetOperations.Stacks.RefusesHandleOfRemovedModule", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraRemovedModuleHandleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::AssetOperations;

	FGuid EmitterHandleId;
	const TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterHandleId));
	if (!System.IsValid() || System->GetEmitterHandles().IsEmpty())
	{
		AddError(TEXT("The test system has an emitter"));
		return false;
	}

	FSetParametersEntry Mass;
	Mass.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass");
	FSetParametersEntry Color;
	Color.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), "Particles.Color");
	const FNiagaraScriptCallHandle Module = AddSetParametersModule(*System, FNiagaraStackHandle::ParticleUpdate(System->GetEmitterHandles()[0]), { Mass }, INDEX_NONE, FAddSetParametersModuleOptions(), false);
	if (!TestTrue(TEXT("A placed module's handle is valid"), Module.IsValid()))
	{
		return false;
	}

	FText Reason;
	TestTrue(TEXT("The placed module takes another entry"), CanAddSetParametersEntry(*System, Module, Color, Reason));
	TestTrue(TEXT("The module is removed"), RemoveModule(*System, Module));
	TestNull(TEXT("The system no longer has the removed module"), Private::FindScriptCall(*System, Module));
	TestFalse(TEXT("A removed module is not removed again"), RemoveModule(*System, Module, false));
	TestFalse(TEXT("A removed module takes no entry"), CanAddSetParametersEntry(*System, Module, Color, Reason));
	TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction());
	TestNotNull(TEXT("Undo has the handle name the module again"), Private::FindScriptCall(*System, Module));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraMergedModuleHandleTest, "Niagara.Editor.AssetOperations.Stacks.KeepsHandleAcrossParentMerge", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraMergedModuleHandleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::AssetOperations;

	const TStrongObjectPtr<UNiagaraEmitter> Parent(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	Parent->bIsInheritable = true;
	const TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Parent.Get()));
	ON_SCOPE_EXIT
	{
		System->KillAllActiveCompilations();
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
	};
	const FVersionedNiagaraEmitter Child = System->GetEmitterHandle(0).GetInstance();
	if (!TestTrue(TEXT("The system's emitter inherits from the parent"), Child.GetEmitterData() != nullptr && Child.GetEmitterData()->GetParent().Emitter == Parent.Get()))
	{
		return false;
	}

	FSetParametersEntry Mass;
	Mass.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass");
	FAddSetParametersModuleOptions Options;
	Options.bRequestCompile = false;
	const FNiagaraScriptCallHandle Module = AddSetParametersModule(*System, FNiagaraStackHandle::ParticleUpdate(System->GetEmitterHandle(0)), { Mass }, INDEX_NONE, Options, false);
	const UNiagaraNodeFunctionCall* NodeBeforeMerge = Private::FindScriptCall(*System, Module);
	if (!TestNotNull(TEXT("The child has its own module"), NodeBeforeMerge))
	{
		return false;
	}

	const TArray<FNiagaraScriptCallInputHandle> InputsBeforeMerge = GetInputs(*System, Module);
	if (!TestFalse(TEXT("The module lists its input"), InputsBeforeMerge.IsEmpty()))
	{
		return false;
	}

	// A change in the parent, so the merge has something to bring in and replaces the child's graph.
	UNiagaraGraph* ParentGraph = CastChecked<UNiagaraScriptSource>(Parent->GetLatestEmitterData()->GraphSource)->NodeGraph;
	const FNiagaraVariable ParentTarget(FNiagaraTypeDefinition::GetFloatDef(), FName("Particles.MergedFromParent"));
	FNiagaraStackGraphUtilities::AddParameterModuleToStack({ ParentTarget }, *ParentGraph->FindOutputNode(ENiagaraScriptUsage::ParticleSpawnScript), INDEX_NONE, { TEXT("1.0") });
	const UNiagaraScriptSourceBase* SourceBeforeMerge = Child.GetEmitterData()->GraphSource;
	Child.Emitter->MergeChangesFromParent();
	if (!TestTrue(TEXT("The merge replaces the child's graph"), Child.GetEmitterData()->GraphSource != SourceBeforeMerge))
	{
		return false;
	}

	const UNiagaraNodeFunctionCall* NodeAfterMerge = Private::FindScriptCall(*System, Module);
	TestTrue(TEXT("The handle names the module the merge made in place of the old one"), NodeAfterMerge != nullptr && NodeAfterMerge != NodeBeforeMerge && NodeAfterMerge->GetGraph() == CastChecked<UNiagaraScriptSource>(Child.GetEmitterData()->GraphSource)->NodeGraph);
	TestTrue(TEXT("The handle still names a module"), Private::FindScriptCallKind(*System, Module) == ENiagaraScriptCallKind::Module);
	TestTrue(TEXT("The module is listed under the same handle"), GetModules(*System, Module.GetStack()).Contains(Module));
	const FNiagaraFloat Value(3.0f);
	TestTrue(TEXT("An input handle read before the merge still sets the input"), SetLocalInputValue(*System, InputsBeforeMerge[0], FConstStructView::Make(Value), false));
	TestTrue(TEXT("The merged module lists the input under the same handle"), GetInputs(*System, Module).Contains(InputsBeforeMerge[0]));
	TestTrue(TEXT("The handle removes the merged module"), RemoveModule(*System, Module, false));
	TestNull(TEXT("The removed module is gone"), Private::FindScriptCall(*System, Module));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraMovedModuleHandleTest, "Niagara.Editor.AssetOperations.Stacks.KeepsHandleOnReorderButNotAcrossStacks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraMovedModuleHandleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::AssetOperations;

	FGuid EmitterHandleId;
	const TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterHandleId));
	UNiagaraScript* UpdateScript = System.IsValid() ? FNiagaraEditorUtilities::GetScriptFromSystem(*System, EmitterHandleId, ENiagaraScriptUsage::ParticleUpdateScript, FGuid()) : nullptr;
	if (!TestNotNull(TEXT("The test system's emitter has a particle update script"), UpdateScript))
	{
		return false;
	}

	const FNiagaraStackHandle ParticleUpdate = FNiagaraStackHandle::ParticleUpdate(System->GetEmitterHandles()[0]);
	const FNiagaraStackHandle ParticleSpawn = FNiagaraStackHandle::ParticleSpawn(System->GetEmitterHandles()[0]);
	FSetParametersEntry Mass;
	Mass.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass");
	FAddSetParametersModuleOptions Options;
	Options.bRequestCompile = false;
	FSetParametersEntry Color;
	Color.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), "Particles.Color");
	const FNiagaraScriptCallHandle Other = AddSetParametersModule(*System, ParticleUpdate, { Color }, 0, Options, false);
	const FNiagaraScriptCallHandle Module = AddSetParametersModule(*System, ParticleUpdate, { Mass }, INDEX_NONE, Options, false);
	UNiagaraNodeFunctionCall* Node = Private::FindScriptCall(*System, Module);
	if (!TestNotNull(TEXT("The module is placed"), Node))
	{
		return false;
	}

	UNiagaraNodeFunctionCall* Reordered = nullptr;
	FNiagaraStackGraphUtilities::MoveModule(*UpdateScript, *Node, *System, EmitterHandleId, ENiagaraScriptUsage::ParticleUpdateScript, FGuid(), 0, false, Reordered);
	if (!TestNotNull(TEXT("The module moves ahead of the other one"), Reordered))
	{
		return false;
	}

	const TArray<FNiagaraScriptCallHandle> UpdateModules = GetModules(*System, ParticleUpdate);
	TestTrue(TEXT("The other module keeps its handle too"), Other.IsValid() && UpdateModules.Contains(Other));
	TestTrue(TEXT("A module moved within its stack keeps its handle"), Private::FindScriptCall(*System, Module) == Reordered && !UpdateModules.IsEmpty() && UpdateModules[0] == Module);

	UNiagaraNodeFunctionCall* Moved = nullptr;
	FNiagaraStackGraphUtilities::MoveModule(*UpdateScript, *Reordered, *System, EmitterHandleId, ENiagaraScriptUsage::ParticleSpawnScript, FGuid(), INDEX_NONE, false, Moved);
	if (!TestNotNull(TEXT("The module moves to particle spawn"), Moved))
	{
		return false;
	}

	TestNull(TEXT("The stack the handle names no longer has the module"), Private::FindScriptCall(*System, Module));
	TestFalse(TEXT("The handle no longer removes the module"), RemoveModule(*System, Module, false));
	const FNiagaraScriptCallHandle MovedModule = Private::MakeScriptCallHandle(*System, *Moved);
	TestTrue(TEXT("The moved module has a handle of its new stack"), MovedModule.IsValid() && MovedModule.GetStack() == ParticleSpawn && !(MovedModule == Module));
	TestTrue(TEXT("Its new stack lists it under that handle"), GetModules(*System, ParticleSpawn).Contains(MovedModule));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraSharedNodeIdHandleTest, "Niagara.Editor.AssetOperations.Stacks.TellsEmittersWithSharedNodeIdsApart", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraSharedNodeIdHandleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::AssetOperations;

	FGuid EmitterHandleId;
	const TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterHandleId));
	if (!System.IsValid() || System->GetEmitterHandles().IsEmpty())
	{
		AddError(TEXT("The test system has an emitter"));
		return false;
	}

	const FNiagaraEmitterHandle First = System->GetEmitterHandles()[0];
	const FNiagaraEmitterHandle Twin = System->DuplicateEmitterHandle(First, FName("Twin"));
	FSetParametersEntry Mass;
	Mass.Target = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), "Particles.Mass");
	FAddSetParametersModuleOptions Options;
	Options.bRequestCompile = false;
	Options.NodeId = FGuid::NewGuid();
	const FNiagaraScriptCallHandle FirstModule = AddSetParametersModule(*System, FNiagaraStackHandle::ParticleUpdate(First), { Mass }, INDEX_NONE, Options, false);
	const FNiagaraScriptCallHandle TwinModule = AddSetParametersModule(*System, FNiagaraStackHandle::ParticleUpdate(Twin), { Mass }, INDEX_NONE, Options, false);
	const UNiagaraNodeFunctionCall* FirstNode = Private::FindScriptCall(*System, FirstModule);
	const UNiagaraNodeFunctionCall* TwinNode = Private::FindScriptCall(*System, TwinModule);
	if (!TestTrue(TEXT("Both emitters take a module with the same node id"), FirstNode != nullptr && TwinNode != nullptr && FirstNode->NodeGuid == Options.NodeId && TwinNode->NodeGuid == Options.NodeId))
	{
		return false;
	}

	TestTrue(TEXT("Each handle names its own emitter's module"), FirstNode != TwinNode && !(FirstModule == TwinModule));
	TestTrue(TEXT("Removing one emitter's module succeeds"), RemoveModule(*System, FirstModule, false));
	TestNull(TEXT("The removed module is gone"), Private::FindScriptCall(*System, FirstModule));
	TestTrue(TEXT("The other emitter's module is untouched"), Private::FindScriptCall(*System, TwinModule) == TwinNode);

	FGuid OtherEmitterHandleId;
	const TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(OtherEmitterHandleId));
	TestNull(TEXT("A system without the handle's emitter does not have the module"), Private::FindScriptCall(*OtherSystem, TwinModule));
	TestFalse(TEXT("And removes nothing for it"), RemoveModule(*OtherSystem, TwinModule, false));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraMalformedStackHandleTest, "Niagara.Editor.AssetOperations.Stacks.RejectsHandleWhoseFieldsDoNotFitItsUsage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraMalformedStackHandleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::AssetOperations;

	// The factories cannot make these; a script assembles them from the handle's fields.
	const auto MakeFromFields = [](const FGuid& EmitterId, ENiagaraScriptUsage Usage, const FGuid& UsageId)
	{
		const UScriptStruct* Struct = FNiagaraStackHandle::StaticStruct();
		FNiagaraStackHandle Handle;
		*Struct->FindPropertyByName(FName("EmitterId"))->ContainerPtrToValuePtr<FGuid>(&Handle) = EmitterId;
		*Struct->FindPropertyByName(FName("Usage"))->ContainerPtrToValuePtr<ENiagaraScriptUsage>(&Handle) = Usage;
		*Struct->FindPropertyByName(FName("UsageId"))->ContainerPtrToValuePtr<FGuid>(&Handle) = UsageId;
		return Handle;
	};

	const FGuid EmitterId = FGuid::NewGuid();
	const FGuid UsageId = FGuid::NewGuid();
	TestTrue(TEXT("Fields that fit a system stack make the factory's handle"), MakeFromFields(FGuid(), ENiagaraScriptUsage::SystemUpdateScript, FGuid()) == FNiagaraStackHandle::SystemUpdate() && FNiagaraStackHandle::SystemUpdate().IsValid());
	TestTrue(TEXT("Fields that fit a particle stack are valid"), MakeFromFields(EmitterId, ENiagaraScriptUsage::ParticleUpdateScript, FGuid()).IsValid());
	TestTrue(TEXT("Fields that fit a simulation stage are valid"), MakeFromFields(EmitterId, ENiagaraScriptUsage::ParticleSimulationStageScript, UsageId).IsValid());
	TestFalse(TEXT("A system stack with a usage id is invalid"), MakeFromFields(FGuid(), ENiagaraScriptUsage::SystemUpdateScript, UsageId).IsValid());
	TestFalse(TEXT("A system stack with an emitter is invalid"), MakeFromFields(EmitterId, ENiagaraScriptUsage::SystemSpawnScript, FGuid()).IsValid());
	TestFalse(TEXT("A particle stack with a usage id is invalid"), MakeFromFields(EmitterId, ENiagaraScriptUsage::ParticleUpdateScript, UsageId).IsValid());
	TestFalse(TEXT("A particle stack without an emitter is invalid"), MakeFromFields(FGuid(), ENiagaraScriptUsage::ParticleSpawnScript, FGuid()).IsValid());
	TestFalse(TEXT("An event handler without an id is invalid"), MakeFromFields(EmitterId, ENiagaraScriptUsage::ParticleEventScript, FGuid()).IsValid());
	TestFalse(TEXT("A usage no stack has is invalid"), MakeFromFields(EmitterId, ENiagaraScriptUsage::Function, FGuid()).IsValid());

	FGuid EmitterHandleId;
	const TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(EmitterHandleId));
	TestTrue(TEXT("The system lists the modules of its update stack"), GetModules(*System, FNiagaraStackHandle::SystemUpdate()).Num() > 0);
	TestEqual(TEXT("And none for the same stack with a usage id"), GetModules(*System, MakeFromFields(FGuid(), ENiagaraScriptUsage::SystemUpdateScript, UsageId)).Num(), 0);
	return !HasAnyErrors();
}

#endif
