// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "AssetOperations/NiagaraGraphAssetOperations.h"
#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "Misc/ScopeExit.h"
#include "GraphEditAction.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeInput.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/HierarchyEditor/NiagaraSummaryViewViewModel.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraEmitterViewModel.h"
#include "ViewModels/NiagaraParameterPanelViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/NiagaraScratchPadViewModel.h"
#include "ViewModels/NiagaraScratchPadScriptViewModel.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace
{
struct FGraphChangeTestSystem
{
	FGraphChangeTestSystem()
		: Emitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter())
		, System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()))
		, Model(MakeShared<FNiagaraSystemViewModel>())
	{
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Options.MessageLogGuid = FGuid::NewGuid();
		Model->Initialize(*System, Options);
	}

	~FGraphChangeTestSystem()
	{
		if (Model.IsValid())
		{
			Model->Cleanup();
		}

		System->KillAllActiveCompilations();
	}

	TStrongObjectPtr<UNiagaraEmitter> Emitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TSharedPtr<FNiagaraSystemViewModel> Model;
};
}

BEGIN_DEFINE_SPEC(FNiagaraGraphChangeSpec, "Niagara.Editor.GraphChanges", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FNiagaraGraphChangeSpec)

void FNiagaraGraphChangeSpec::Define()
{
	It("Graph changes include edits and recompile invalidation while preserving engine notifications", [this]()
	{
		TStrongObjectPtr<UNiagaraGraph> Graph(NewObject<UNiagaraGraph>());
		int32 EngineChanges = 0;
		int32 Recompiles = 0;
		int32 GraphChanges = 0;
		int32 DIChanges = 0;
		FEdGraphEditAction LastAction;
		Graph->AddOnGraphChangedHandler(FOnGraphChanged::FDelegate::CreateLambda([&EngineChanges](const FEdGraphEditAction&)
		{
			++EngineChanges;
		}));
		Graph->OnDataInterfaceChanged().AddLambda([&DIChanges]()
		{
			++DIChanges;
		});
		const FDelegateHandle Handle = UE::Niagara::AssetOperations::OnGraphChanged().AddLambda([this, &Graph, &GraphChanges, &LastAction, &Recompiles](const UNiagaraGraph& Sender, const FEdGraphEditAction& Action)
		{
			if (&Sender != Graph.Get())
			{
				return;
			}

			++GraphChanges;
			Recompiles += (Action.Action & GRAPHACTION_GenericNeedsRecompile) != 0 ? 1 : 0;
			LastAction = Action;
		});

		ON_SCOPE_EXIT
		{
			UE::Niagara::AssetOperations::OnGraphChanged().Remove(Handle);
		};

		UNiagaraNodeInput* Node = NewObject<UNiagaraNodeInput>(Graph.Get());
		Graph->AddNode(Node, true);
		TestTrue(TEXT("Addition preserves node identity and user intent"), (LastAction.Action & GRAPHACTION_AddNode) != 0 && LastAction.Nodes.Contains(Node) && LastAction.bUserInvoked);
		TestEqual(TEXT("Addition is delivered once"), GraphChanges, 1);
		TestEqual(TEXT("Engine addition notification is retained"), EngineChanges, 1);
		Graph->RemoveNode(Node);
		TestTrue(TEXT("Removal identifies the removed node"), LastAction.Action == GRAPHACTION_RemoveNode && LastAction.Nodes.Contains(Node));
		TestEqual(TEXT("Removal and link-change recompiles reach the same graph channel"), GraphChanges, EngineChanges + Recompiles);
		const int32 RecompilesBefore = Recompiles;
		const int32 ChangesBefore = GraphChanges;
		Graph->NotifyGraphNeedsRecompile();
		TestTrue(TEXT("Recompile retains the existing action flag"), (LastAction.Action & GRAPHACTION_GenericNeedsRecompile) != 0);
		TestEqual(TEXT("Recompile is delivered once"), Recompiles, RecompilesBefore + 1);
		TestEqual(TEXT("Recompile does not enter the engine graph-editor route"), EngineChanges, 2);
		TestEqual(TEXT("Recompile reaches graph listeners"), GraphChanges, ChangesBefore + 1);
		Graph->NotifyGraphChanged();
		TestEqual(TEXT("Generic change is delivered once"), GraphChanges, ChangesBefore + 2);
		Graph->NotifyGraphDataInterfaceChanged();
		TestEqual(TEXT("DI changes retain their semantic event"), DIChanges, 1);
		TestEqual(TEXT("DI changes do not masquerade as structural graph edits"), GraphChanges, ChangesBefore + 2);
		UE::Niagara::AssetOperations::OnGraphChanged().Remove(Handle);
		Graph->NotifyGraphChanged();
		TestEqual(TEXT("Unsubscribed listener receives no more notifications"), GraphChanges, ChangesBefore + 2);
	});

	It("Parameter creation rename and removal retain semantic notifications", [this]()
	{
		TStrongObjectPtr<UNiagaraGraph> Graph(NewObject<UNiagaraGraph>());
		TArray<TInstancedStruct<FNiagaraParametersChangedData>> Changes;
		int32 UnspecifiedChanges = 0;
		Graph->OnParametersChanged().AddLambda([&Changes, &UnspecifiedChanges](TOptional<TInstancedStruct<FNiagaraParametersChangedData>> Change)
		{
			if (Change.IsSet())
			{
				Changes.Add(Change.GetValue());
			}
			else
			{
				++UnspecifiedChanges;
			}
		});
		const FNiagaraVariable Original(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.EventBefore"));
		const FNiagaraVariable Renamed(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.EventAfter"));
		UNiagaraScriptVariable* Variable = Graph->AddParameter(Original);
		if (!TestEqual(TEXT("Creation emits one parameter event"), Changes.Num(), 1))
		{
			return;
		}

		const FNiagaraParameterCreatedData* Created = Changes.Last().GetPtr<FNiagaraParameterCreatedData>();
		TestTrue(TEXT("Creation identifies the script variable"), Created && Created->NewScriptVariable == Variable);
		Changes.Empty();
		TestTrue(TEXT("Parameter rename succeeds"), Graph->RenameParameter(Original, Renamed.GetName()));
		const TInstancedStruct<FNiagaraParametersChangedData>* Rename = Changes.FindByPredicate([](const TInstancedStruct<FNiagaraParametersChangedData>& Change)
		{
			return Change.GetPtr<FNiagaraParameterRenamedData>() != nullptr;
		});
		if (!TestNotNull(TEXT("Rename retains its parameter-specific details"), Rename))
		{
			return;
		}

		const FNiagaraParameterRenamedData& RenameData = Rename->Get<FNiagaraParameterRenamedData>();
		TestTrue(TEXT("Rename retains both variable references"), RenameData.OldScriptVariable.IsValid() && RenameData.NewScriptVariable.IsValid());
		TestEqual(TEXT("Renamed variable carries the new name"), RenameData.NewScriptVariable->Variable.GetName(), Renamed.GetName());
		const int32 BeforeRemoval = UnspecifiedChanges;
		Graph->RemoveParameter(Renamed);
		TestEqual(TEXT("Removal retains its generic parameter notification"), UnspecifiedChanges, BeforeRemoval + 1);
	});

	It("Reentrant graph changes retain each dispatch action", [this]()
	{
		TStrongObjectPtr<UNiagaraGraph> Graph(NewObject<UNiagaraGraph>());
		int32 Notifications = 0;
		const FDelegateHandle Handle = UE::Niagara::AssetOperations::OnGraphChanged().AddLambda([this, &Graph, &Notifications](const UNiagaraGraph& ChangedGraph, const FEdGraphEditAction& Action)
		{
			if (&ChangedGraph != Graph.Get())
			{
				return;
			}

			++Notifications;
			if ((Action.Action & GRAPHACTION_AddNode) != 0)
			{
				const int32 OuterAction = Action.Action;
				Graph->NotifyGraphChanged();
				TestEqual(TEXT("Nested broadcast does not overwrite outer action"), Action.Action, OuterAction);
			}
		});
		ON_SCOPE_EXIT
		{
			UE::Niagara::AssetOperations::OnGraphChanged().Remove(Handle);
		};

		Graph->AddNode(NewObject<UNiagaraNodeInput>(Graph.Get()));
		TestEqual(TEXT("Both changes publish synchronously"), Notifications, 2);
	});

	It("System views handle current graphs through one global subscription", [this]()
	{
		FGraphChangeTestSystem Fixture;
		TStrongObjectPtr<UNiagaraSystem>& System = Fixture.System;
		TSharedPtr<FNiagaraSystemViewModel>& Model = Fixture.Model;
		const FGuid EmitterId = System->GetEmitterHandles()[0].GetId();
		UNiagaraGraph* SystemGraph = CastChecked<UNiagaraScriptSource>(System->GetSystemSpawnScript()->GetLatestSource())->NodeGraph;
		TStrongObjectPtr<UNiagaraGraph> EmitterGraph(CastChecked<UNiagaraScriptSource>(System->GetEmitterHandles()[0].GetEmitterData()->GraphSource)->NodeGraph.Get());
		TestTrue(TEXT("System scripts share one graph"), System->GetSystemSpawnScript()->GetLatestSource() == System->GetSystemUpdateScript()->GetLatestSource());
		Model->RefreshAll();
		TestTrue(TEXT("Refresh retains the global subscription"), UE::Niagara::AssetOperations::OnGraphChanged().IsBoundToObject(Model.Get()));
		for (bool bSystemGraph : { false, true })
		{
			UNiagaraGraph* Graph = bSystemGraph ? SystemGraph : EmitterGraph.Get();
			const FGuid HandleId = bSystemGraph ? FGuid() : EmitterId;
			const int32 Before = Model->GetStackModuleDataByEmitterHandleId(HandleId).Num();
			UNiagaraNodeOutput* Output = Graph->FindOutputNode(bSystemGraph ? ENiagaraScriptUsage::SystemSpawnScript : ENiagaraScriptUsage::EmitterSpawnScript);
			UNiagaraNodeAssignment* Assignment = FNiagaraStackGraphUtilities::AddParameterModuleToStack({FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), bSystemGraph ? TEXT("System.PayloadTest") : TEXT("Emitter.PayloadTest"))}, *Output, INDEX_NONE, {TEXT("0.0")});
			TestEqual(TEXT("Graph editing invalidates the SVM module cache"), Model->GetStackModuleDataByEmitterHandleId(HandleId).Num(), Before + 1);
			Graph->NotifyGraphNeedsRecompile();
			const TArray<FNiagaraStackModuleData>& Modules = Model->GetStackModuleDataByEmitterHandleId(HandleId);
			TestTrue(TEXT("Recompile notification retains the authored module"), Modules.ContainsByPredicate([Assignment](const FNiagaraStackModuleData& Data)
			{
				return Data.WeakModuleNode == Assignment;
			}));
		}

		UE::Niagara::AssetOperations::DeleteEmitters(*System, {EmitterId}, false);
		EmitterGraph->NotifyGraphNeedsRecompile();
		TestTrue(TEXT("Emitter deletion retains the global subscription"), UE::Niagara::AssetOperations::OnGraphChanged().IsBoundToObject(Model.Get()));
		Model->Cleanup();
		TestFalse(TEXT("Cleanup removes the global subscription"), UE::Niagara::AssetOperations::OnGraphChanged().IsBoundToObject(Model.Get()));
		Model.Reset();
		SystemGraph->NotifyGraphChanged();
		EmitterGraph->NotifyGraphNeedsRecompile();
	});

	It("Script parameter panel reinitialization replaces its global subscription", [this]()
	{
		FGraphChangeTestSystem Fixture;
		TSharedPtr<FNiagaraScratchPadScriptViewModel> Script = Fixture.Model->GetScriptScratchPadViewModel()->CreateNewScript(ENiagaraScriptUsage::Module, ENiagaraScriptUsage::ParticleUpdateScript, FNiagaraTypeDefinition());
		if (!TestTrue(TEXT("Scratchpad creation succeeds"), Script.IsValid()))
		{
			return;
		}

		TSharedRef<FNiagaraScriptToolkitParameterPanelViewModel> Panel = MakeShared<FNiagaraScriptToolkitParameterPanelViewModel>(Script);
		ON_SCOPE_EXIT
		{
			Panel->Cleanup();
			TestFalse(TEXT("Cleanup removes the panel's global subscription"), UE::Niagara::AssetOperations::OnGraphChanged().IsBoundToObject(&Panel.Get()));
		};
		const FScriptToolkitUIContext Context;
		Panel->Init(Context);
		Panel->Init(Context);
		TestEqual(TEXT("Repeated panel initialization leaves one global subscription"), UE::Niagara::AssetOperations::OnGraphChanged().RemoveAll(&Panel.Get()), 1);
		Panel->Init(Context);
		TestTrue(TEXT("Reinitialization restores the subscription"), UE::Niagara::AssetOperations::OnGraphChanged().IsBoundToObject(&Panel.Get()));
	});

	It("Summary reinitialization replaces its global subscription", [this]()
	{
		FGraphChangeTestSystem Fixture;
		TStrongObjectPtr<UNiagaraSummaryViewViewModel> Summary(Fixture.Model->GetEmitterHandleViewModels()[0]->GetEmitterViewModel()->GetSummaryHierarchyViewModel());
		Fixture.Model->RefreshAll();
		Fixture.Model->RefreshAll();
		TestTrue(TEXT("Refresh reuses the summary view model"), Fixture.Model->GetEmitterHandleViewModels()[0]->GetEmitterViewModel()->GetSummaryHierarchyViewModel() == Summary.Get());
		TestEqual(TEXT("Repeated refresh leaves one summary subscription"), UE::Niagara::AssetOperations::OnGraphChanged().RemoveAll(Summary.Get()), 1);
		Fixture.Model->RefreshAll();
		TestTrue(TEXT("Refresh restores the summary subscription"), UE::Niagara::AssetOperations::OnGraphChanged().IsBoundToObject(Summary.Get()));
		Fixture.Model->Cleanup();
		Fixture.Model.Reset();
		TestFalse(TEXT("Finalization removes the summary subscription"), UE::Niagara::AssetOperations::OnGraphChanged().IsBoundToObject(Summary.Get()));
	});

	It("Scratchpad notifications ignore other systems originals and detached copies", [this]()
	{
		FGraphChangeTestSystem First;
		FGraphChangeTestSystem Second;
		TSharedPtr<FNiagaraScratchPadScriptViewModel> FirstScript = First.Model->GetScriptScratchPadViewModel()->CreateNewScript(ENiagaraScriptUsage::Module, ENiagaraScriptUsage::ParticleUpdateScript, FNiagaraTypeDefinition());
		TSharedPtr<FNiagaraScratchPadScriptViewModel> SecondScript = Second.Model->GetScriptScratchPadViewModel()->CreateNewScript(ENiagaraScriptUsage::Module, ENiagaraScriptUsage::ParticleUpdateScript, FNiagaraTypeDefinition());
		if (!TestTrue(TEXT("Both systems create scratchpad scripts"), FirstScript.IsValid() && SecondScript.IsValid()))
		{
			return;
		}

		FirstScript->ApplyChanges();
		SecondScript->ApplyChanges();
		TestFalse(TEXT("First scratchpad starts clean"), FirstScript->HasUnappliedChanges());
		TestFalse(TEXT("Second scratchpad starts clean"), SecondScript->HasUnappliedChanges());

		UNiagaraGraph* FirstGraph = CastChecked<UNiagaraScriptSource>(FirstScript->GetEditScript().Script->GetLatestSource())->NodeGraph;
		UNiagaraGraph* SecondGraph = CastChecked<UNiagaraScriptSource>(SecondScript->GetEditScript().Script->GetLatestSource())->NodeGraph;
		TStrongObjectPtr<UNiagaraGraph> DetachedGraph(DuplicateObject<UNiagaraGraph>(FirstGraph, GetTransientPackage()));
		DetachedGraph->NotifyGraphNeedsRecompile();
		TestFalse(TEXT("Detached graph changes do not dirty the first scratchpad"), FirstScript->HasUnappliedChanges());
		TestFalse(TEXT("Detached graph changes do not dirty the second scratchpad"), SecondScript->HasUnappliedChanges());

		UNiagaraGraph* OriginalGraph = CastChecked<UNiagaraScriptSource>(FirstScript->GetOriginalScript()->GetLatestSource())->NodeGraph;
		OriginalGraph->NotifyGraphNeedsRecompile();
		TestFalse(TEXT("Original script changes do not dirty its editable copy"), FirstScript->HasUnappliedChanges());

		UNiagaraGraph* SystemGraph = CastChecked<UNiagaraScriptSource>(First.System->GetSystemSpawnScript()->GetLatestSource())->NodeGraph;
		SystemGraph->NotifyGraphNeedsRecompile();
		TestFalse(TEXT("System graph changes do not dirty its scratchpad"), FirstScript->HasUnappliedChanges());
		TestFalse(TEXT("Another system's changes do not dirty the second scratchpad"), SecondScript->HasUnappliedChanges());

		FirstGraph->NotifyGraphNeedsRecompile();
		TestTrue(TEXT("The first scratchpad observes its editable graph"), FirstScript->HasUnappliedChanges());
		TestFalse(TEXT("The second scratchpad ignores the first editable graph"), SecondScript->HasUnappliedChanges());
		FirstScript->ApplyChanges();
		SecondGraph->NotifyGraphNeedsRecompile();
		TestFalse(TEXT("Applying retains isolation from other editable graphs"), FirstScript->HasUnappliedChanges());
		TestTrue(TEXT("The second scratchpad observes its editable graph"), SecondScript->HasUnappliedChanges());

		First.Model->RefreshAll();
		First.Model->RefreshAll();
		TestEqual(TEXT("Refreshing does not duplicate the system's global subscription"), UE::Niagara::AssetOperations::OnGraphChanged().RemoveAll(First.Model.Get()), 1);
	});

}

#endif
