// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeEditingSubsystem.h"

#include "SStateTreeView.h"
#include "StateTree.h"
#include "StateTreeCompiler.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeCompilerManager.h"
#include "StateTreeDelegates.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorResult.h"
#include "StateTreeEditorModule.h"
#include "StateTreeEditorSchema.h"
#include "StateTreeEditorDataExtension.h"
#include "StateTreeExecutionContext.h"
#include "StateTreeExecutionContextTypes.h"
#include "StateTreeInstanceData.h"
#include "StateTreeModule.h"
#include "StateTreeNodeBase.h"
#include "StateTreeObjectHash.h"
#include "StateTreeReference.h"
#include "StateTreeConditionBase.h"
#include "StateTreeState.h"
#include "StateTreeTaskBase.h"
#include "Blueprint/StateTreeNodeBlueprintBase.h"
#include "Components/ActorComponent.h"
#include "Customizations/StateTreeEditorNodeUtils.h"
#include "Common/ProviderLock.h"
#include "Debugger/StateTreeDebugger.h"
#include "Debugger/StateTreeTraceProvider.h"
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/DebuggerCommands.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"
#include "ScopedTransaction.h"
#include "Simulation/StateTreeSimulationExecution.h"
#include "Simulation/StateTreeSimulationUtils.h"
#include "StructUtils/InstancedStruct.h"
#include "Trace/StoreClient.h"
#include "TraceServices/AnalysisService.h"
#include "TraceServices/ITraceServicesModule.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Modules/ModuleManager.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StateTreeEditingSubsystem)

/** A simulation started with StartSimulation. Keeps its State Tree alive: one collected while the simulation waits at a condition would be read by the rest of that tick. */
struct FStateTreeScriptSimulation
{
	TStrongObjectPtr<UStateTree> StateTree;
	/** Declared after StateTree so that it is destroyed, and its thread ended, first. */
	TSharedPtr<UE::StateTree::Editor::Simulation::FSimulationExecution> Execution;
};

#if WITH_STATETREE_TRACE_DEBUGGER
/**
 * A trace analysis started with StartDebuggerAnalysis or StartDebuggerAnalysisFromFile. It reads the trace as the Rewind Debugger's
 * State Tree track does: its own analysis session, and the events of one selected instance through the State Tree trace provider.
 */
struct FStateTreeScriptDebuggerAnalysis final : UE::StateTreeDebugger::ITraceReader
{
	FStateTreeScriptDebuggerAnalysis() = default;
	UE_NONCOPYABLE(FStateTreeScriptDebuggerAnalysis);

	virtual ~FStateTreeScriptDebuggerAnalysis() override
	{
		if (Session.IsValid())
		{
			Session->Stop(/*bWaitOnAnalysis*/true);
		}
	}

	//~ Begin UE::StateTreeDebugger::ITraceReader interface
	virtual UE::StateTreeDebugger::FInstanceEventCollection* GetOrCreateEventCollection(const FStateTreeInstanceDebugId InstanceId) override
	{
		return EventCollection.IsValid() && EventCollection.InstanceId == InstanceId ? &EventCollection : nullptr;
	}

	virtual void OnTraceEventProcessed(const FStateTreeInstanceDebugId InstanceId, const FStateTreeTraceEventVariantType& Event) override
	{
		Visit([this](const auto& TypedEvent)
			{
				LastRecordedTime = FMath::Max(LastRecordedTime, TypedEvent.RecordingWorldTime);
			}, Event);
	}
	//~ End UE::StateTreeDebugger::ITraceReader interface

	TSharedPtr<const TraceServices::IAnalysisSession> Session;
	/** The live trace analysed, or INDEX_NONE for a trace file. */
	int64 TraceID = INDEX_NONE;
	/** The trace file analysed, if any. */
	FString TraceFilePath;
	/** The analysed tree. Its events are read only while it is loaded. */
	TStrongObjectPtr<const UStateTree> StateTree;
	/** The tree the selected instance runs: the analysed tree, or one that uses it as a linked asset. */
	TStrongObjectPtr<const UStateTree> InstanceStateTree;
	TArray<TWeakObjectPtr<const UStateTree>> InstanceLinkedStateTrees;
	/** The selected instance's events; invalid until an instance is selected. */
	UE::StateTreeDebugger::FInstanceEventCollection EventCollection;
	UE::StateTreeDebugger::FScrubState ScrubState{ &EventCollection };
	double LastTraceReadTime = 0.;
	double LastRecordedTime = 0.;
	double ScrubTime = 0.;
	/** Set when a tree the analysis reads is compiled: the recorded state and node indices may no longer match its compiled data. */
	bool bTreeCompiledSince = false;
};

namespace UE::StateTree::Editor::Private
{
	TArray<TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>> GetDebuggerInstanceDescriptors(const FStateTreeScriptDebuggerAnalysis& Analysis, const UStateTree& StateTree);
}
#else
struct FStateTreeScriptDebuggerAnalysis
{
};
#endif // WITH_STATETREE_TRACE_DEBUGGER

namespace UE::StateTree::Editor
{
	bool bUseHashToDetermineIfAssetNeedsCompile = true;
	FAutoConsoleVariableRef CVarUseHashToDetermineIfAssetNeedsCompile(
		TEXT("StateTree.Compiler.UseHashToDetermineIfAssetNeedsCompile"),
		bUseHashToDetermineIfAssetNeedsCompile,
		TEXT("Use the hash to determine if the asset is dirty and requires compilation.\n")
	);
}

UStateTreeEditingSubsystem::UStateTreeEditingSubsystem()
{
	PostGarbageCollectHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddUObject(this, &UStateTreeEditingSubsystem::HandlePostGarbageCollect);
	PostCompileHandle = UE::StateTree::Delegates::OnPostCompile.AddUObject(this, &UStateTreeEditingSubsystem::HandlePostCompile);
}

void UStateTreeEditingSubsystem::Deinitialize()
{
	// Simulation threads and trace analyses must end while the modules they use are loaded.
	Simulations.Reset();
	DebuggerAnalyses.Reset();
	if (PreValidateHandle.IsValid())
	{
		if (FStateTreeEditorModule* EditorModule = FModuleManager::GetModulePtr<FStateTreeEditorModule>(TEXT("StateTreeEditorModule")))
		{
			EditorModule->OnPreValidateStateTree().Remove(PreValidateHandle);
		}
		PreValidateHandle.Reset();
	}
	UE::Editor::PIE::OnBegin.Remove(BeginPIEHandle);
	BeginPIEHandle.Reset();
	FTSTicker::RemoveTicker(SimulationTickerHandle);
	SimulationTickerHandle.Reset();
	Super::Deinitialize();
}

void UStateTreeEditingSubsystem::BeginDestroy()
{
	Simulations.Reset();
	DebuggerAnalyses.Reset();
	UE::StateTree::Delegates::OnPostCompile.Remove(PostCompileHandle);
	FCoreUObjectDelegates::GetPostGarbageCollect().Remove(PostGarbageCollectHandle);
	Super::BeginDestroy();
}

bool UStateTreeEditingSubsystem::CompileStateTree(TNotNull<UStateTree*> InStateTree, FStateTreeCompilerLog& InOutLog)
{
	return UE::StateTree::Compiler::FCompilerManager::CompileSynchronously(InStateTree, InOutLog);
}

bool UStateTreeEditingSubsystem::K2_CompileStateTree(UStateTree* InStateTree)
{
	return CompileStateTreeWithResult(InStateTree).bSuccess;
}

FStateTreeEditorResult UStateTreeEditingSubsystem::CompileStateTreeWithResult(UStateTree* InStateTree)
{
	if (InStateTree == nullptr)
	{
		return FStateTreeEditorResult::MakeFailure(NSLOCTEXT("StateTreeEditor", "CompileNoAsset", "No StateTree asset was given."));
	}

	FStateTreeCompilerLog CompilerLog;
	const bool bSuccess = CompileStateTree(InStateTree, CompilerLog);

	return FStateTreeEditorResult::MakeFromLog(bSuccess, CompilerLog);
}

bool UStateTreeEditingSubsystem::NeedsRecompile(TNotNull<const UStateTree*> InStateTree)
{
	bool bIsDirty = InStateTree->IsEditorDataDirty();
	if (!bIsDirty && UE::StateTree::Editor::bUseHashToDetermineIfAssetNeedsCompile)
	{
		const uint32 CurrentHash = CalculateStateTreeHash(InStateTree);
		bIsDirty = InStateTree->LastCompiledEditorDataHash != CurrentHash;
	}
	return bIsDirty;
}

bool UStateTreeEditingSubsystem::K2_NeedsRecompile(UStateTree* InStateTree) const
{
	if (InStateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass the State Tree to check; got None."));
		return false;
	}

	return NeedsRecompile(InStateTree);
}

namespace UE::StateTree::Editor::Private
{
	/** The editor data that the repair pass can change, recorded so the report can compare it with the data after the pass. */
	struct FRepairSnapshot
	{
		TMap<const FStateTreeEditorNode*, FGuid> NodeIDs;
		TSet<FGuid> ValidNodeIDs;
		TMap<const UStateTreeState*, TPair<const UStateTreeState*, const UObject*>> ParentsAndOuters;
		TSet<FGuid> BindingTargetStructIDs;
		int32 BindingCount = 0;
	};

	/** Visits the nodes FixDuplicateIDs gives new IDs to, which are also the nodes the editor schema removes. */
	void VisitRepairableNodes(TNotNull<UStateTreeEditorData*> InEditorData, TFunctionRef<void(const FStateTreeEditorNode&)> Visit)
	{
		auto VisitNodes = [&Visit](const TConstArrayView<FStateTreeEditorNode> Nodes)
			{
				for (const FStateTreeEditorNode& Node : Nodes)
				{
					Visit(Node);
				}
			};

		VisitNodes(InEditorData->Evaluators);
		VisitNodes(InEditorData->GlobalTasks);
		InEditorData->VisitHierarchy([&Visit, &VisitNodes](UStateTreeState& State, UStateTreeState* /*ParentState*/)
			{
				VisitNodes(State.EnterConditions);
				VisitNodes(State.Considerations);
				VisitNodes(State.Tasks);
				Visit(State.SingleTask);
				for (const FStateTreeTransition& Transition : State.Transitions)
				{
					VisitNodes(Transition.Conditions);
				}
				return EStateTreeVisitor::Continue;
			});
	}

	/** Records InEditorData for undo, without marking it dirty, and takes the snapshot. */
	FRepairSnapshot ModifyAndSnapshot(TNotNull<UStateTreeEditorData*> InEditorData)
	{
		FRepairSnapshot Snapshot;

		InEditorData->Modify(/*bAlwaysMarkDirty*/false);
		VisitRepairableNodes(InEditorData, [&Snapshot](const FStateTreeEditorNode& Node)
			{
				Snapshot.NodeIDs.Add(&Node, Node.ID);
				if (Node.ID.IsValid())
				{
					Snapshot.ValidNodeIDs.Add(Node.ID);
				}
			});
		InEditorData->VisitHierarchy([&Snapshot](UStateTreeState& State, UStateTreeState* /*ParentState*/)
			{
				// The repair pass does not record every state it changes.
				State.Modify(/*bAlwaysMarkDirty*/false);
				Snapshot.ParentsAndOuters.Add(&State, TPair<const UStateTreeState*, const UObject*>(State.Parent.Get(), State.GetOuter()));
				return EStateTreeVisitor::Continue;
			});

		const TConstArrayView<FStateTreePropertyPathBinding> Bindings = InEditorData->EditorBindings.GetBindings();
		for (const FStateTreePropertyPathBinding& Binding : Bindings)
		{
			Snapshot.BindingTargetStructIDs.Add(Binding.GetTargetPath().GetStructID());
		}
		Snapshot.BindingCount = Bindings.Num();

		return Snapshot;
	}

	void ReportRepairs(TNotNull<UStateTreeEditorData*> InEditorData, const FRepairSnapshot& InBefore, FStateTreeRepairReport& OutReport)
	{
		// Pointers are only compared, never followed: a node or state created by the pass is simply not in the snapshot.
		TSet<FGuid> RemainingNodeIDs;
		VisitRepairableNodes(InEditorData, [&InBefore, &OutReport, &RemainingNodeIDs](const FStateTreeEditorNode& Node)
			{
				// A removed Single Task is reset in place, so its ID becomes invalid at the same address.
				if (!Node.ID.IsValid())
				{
					return;
				}
				RemainingNodeIDs.Add(Node.ID);

				const FGuid* PreviousID = InBefore.NodeIDs.Find(&Node);
				if (PreviousID && *PreviousID != Node.ID)
				{
					OutReport.NewNodeIDToPreviousID.Add(Node.ID, *PreviousID);
				}
			});

		for (const FGuid& NodeID : InBefore.ValidNodeIDs)
		{
			if (!RemainingNodeIDs.Contains(NodeID))
			{
				OutReport.RemovedNodes.Add(NodeID);
			}
		}

		InEditorData->VisitHierarchy([&InBefore, &OutReport](UStateTreeState& State, UStateTreeState* /*ParentState*/)
			{
				const TPair<const UStateTreeState*, const UObject*>* Previous = InBefore.ParentsAndOuters.Find(&State);
				if (Previous && (Previous->Key != State.Parent.Get() || Previous->Value != State.GetOuter()))
				{
					OutReport.ReparentedStates.Add(&State);
				}
				return EStateTreeVisitor::Continue;
			});

		// Bindings copied to a reassigned node ID target a struct that had no binding before, so they do not offset the removals.
		int32 RemainingBindingCount = 0;
		for (const FStateTreePropertyPathBinding& Binding : InEditorData->EditorBindings.GetBindings())
		{
			if (InBefore.BindingTargetStructIDs.Contains(Binding.GetTargetPath().GetStructID()))
			{
				++RemainingBindingCount;
			}
		}
		OutReport.RemovedBindingCount = FMath::Max(0, InBefore.BindingCount - RemainingBindingCount);
	}
}

FStateTreeRepairReport UStateTreeEditingSubsystem::RepairEditorData(UStateTree* InStateTree)
{
	using namespace UE::StateTree::Editor::Private;

	FStateTreeRepairReport Report;
	if (InStateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass the State Tree to repair; got None."));
		return Report;
	}

	// Whether the pass changes anything is known only after it ran, so everything it can change is recorded before it; the pass
	// can replace the tree's editor data. The transaction buffer drops a transaction without changes when it ends, and
	// Modify(false) does not mark the package dirty.
	FScopedTransaction Transaction(NSLOCTEXT("StateTreeEditor", "RepairEditorData", "Repair State Tree"));
	InStateTree->Modify(/*bAlwaysMarkDirty*/false);

	UStateTreeEditorData* EditorDataBefore = Cast<UStateTreeEditorData>(InStateTree->EditorData);
	const FRepairSnapshot Before = EditorDataBefore ? ModifyAndSnapshot(EditorDataBefore) : FRepairSnapshot();
	// The hash covers serialized properties, not classes, so an editor schema replaced by one of another class can hash the same.
	const UStateTreeEditorSchema* EditorSchemaBefore = EditorDataBefore ? EditorDataBefore->EditorSchema.Get() : nullptr;
	const uint32 HashBefore = CalculateStateTreeHash(InStateTree);

	ValidateStateTree(InStateTree);

	// The pass replaces editor data that is missing or of the wrong class; nothing in the new data is in the snapshot.
	UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(InStateTree->EditorData);
	if (EditorData && EditorData == EditorDataBefore)
	{
		ReportRepairs(EditorData, Before, Report);
	}

	Report.bModified = EditorData != EditorDataBefore
		|| (EditorData && EditorData->EditorSchema.Get() != EditorSchemaBefore)
		|| CalculateStateTreeHash(InStateTree) != HashBefore
		|| !Report.ReparentedStates.IsEmpty()
		|| !Report.NewNodeIDToPreviousID.IsEmpty()
		|| !Report.RemovedNodes.IsEmpty()
		|| Report.RemovedBindingCount > 0;

	// No Cancel() when nothing changed: the transaction buffer drops a transaction without changes when it ends, and cancelling
	// a transaction nested in the caller's would cancel the caller's whole transaction.
	if (!Report.bModified)
	{
		return Report;
	}

	InStateTree->MarkPackageDirty();
	MarkAsModified(InStateTree);
	RequestUIRefresh(InStateTree);
	return Report;
}

TArray<FStateTreeMemoryUsageInfo> UStateTreeEditingSubsystem::GetEstimatedMemoryUsage(UStateTree* InStateTree) const
{
	TArray<FStateTreeMemoryUsageInfo> Result;
	if (InStateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass the State Tree to measure; got None."));
		return Result;
	}

	const TArray<FStateTreeMemoryUsage> MemoryUsages = InStateTree->CalculateEstimatedMemoryUsage();
	if (MemoryUsages.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State Tree '%s' has not compiled successfully, so it has no memory estimate; compile it first."), *InStateTree->GetName()));
		return Result;
	}

	UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(InStateTree->EditorData);
	Result.Reserve(MemoryUsages.Num());
	for (const FStateTreeMemoryUsage& Usage : MemoryUsages)
	{
		FStateTreeMemoryUsageInfo& Info = Result.AddDefaulted_GetRef();
		Info.Name = Usage.Name;
		if (EditorData && Usage.Handle.IsValid())
		{
			Info.State = EditorData->GetMutableStateByID(InStateTree->GetStateIdFromHandle(Usage.Handle));
		}
		Info.NodeCount = Usage.NodeCount;
		Info.EstimatedMemoryUsage = Usage.EstimatedMemoryUsage;
		Info.ChildNodeCount = Usage.ChildNodeCount;
		Info.EstimatedChildMemoryUsage = Usage.EstimatedChildMemoryUsage;
	}

	return Result;
}

void UStateTreeEditingSubsystem::MarkAsPubliclyModified(TNotNull<UStateTree*> InStateTree)
{
	constexpr bool bPubliclyModified = true;
	InStateTree->MarkAsModified(bPubliclyModified);
}

void UStateTreeEditingSubsystem::MarkAsModified(TNotNull<UStateTree*> InStateTree)
{
	constexpr bool bPubliclyModified = false;
	InStateTree->MarkAsModified(bPubliclyModified);
}

void UStateTreeEditingSubsystem::K2_MarkAsModified(UStateTree* InStateTree)
{
	if (InStateTree == nullptr)
	{
		return;
	}

	MarkAsModified(InStateTree);
}

void UStateTreeEditingSubsystem::RequestUIRefresh(TNotNull<UStateTree*> InStateTree)
{
	if (TSharedPtr<FStateTreeViewModel> ViewModel = FindViewModel(InStateTree))
	{
		ViewModel->NotifyAssetChangedExternally();
	}
}

void UStateTreeEditingSubsystem::K2_RequestUIRefresh(UStateTree* InStateTree)
{
	if (InStateTree == nullptr)
	{
		return;
	}

	RequestUIRefresh(InStateTree);
}

TSharedPtr<FStateTreeViewModel> UStateTreeEditingSubsystem::FindViewModel(TNotNull<const UStateTree*> InStateTree) const
{
	const FObjectKey StateTreeKey = InStateTree;
	TSharedPtr<FStateTreeViewModel> ViewModelPtr = StateTreeViewModels.FindRef(StateTreeKey);
	if (ViewModelPtr)
	{
		// The StateTree could be re-instantiated. Can occur when the object is destroyed and recreated in a pool or when reloaded in editor.
		//The object might have the same pointer value or the same path but it's a new object and all weakptr are now invalid.
		if (ViewModelPtr->GetStateTree() == InStateTree)
		{
			return ViewModelPtr.ToSharedRef();
		}
	}
	return nullptr;
}

TSharedRef<FStateTreeViewModel> UStateTreeEditingSubsystem::FindOrAddViewModel(TNotNull<UStateTree*> InStateTree)
{
	const FObjectKey StateTreeKey = InStateTree;
	TSharedPtr<FStateTreeViewModel> ViewModelPtr = StateTreeViewModels.FindRef(StateTreeKey);
	if (ViewModelPtr)
	{
		// The StateTree could be re-instantiated. Can occur when the object is destroyed and recreated in a pool or when reloaded in editor.
		//The object might have the same pointer value or the same path but it's a new object and all weakptr are now invalid.
		if (ViewModelPtr->GetStateTree() == InStateTree)
		{
			return ViewModelPtr.ToSharedRef();
		}
		else
		{
			StateTreeViewModels.Remove(StateTreeKey);
			ViewModelPtr = nullptr;
		}
	}

	ValidateStateTree(InStateTree);

	TSharedRef<FStateTreeViewModel> SharedModel = StateTreeViewModels.Add(StateTreeKey, MakeShared<FStateTreeViewModel>()).ToSharedRef();
	UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(InStateTree->EditorData);
	SharedModel->Init(EditorData);

	return SharedModel;
}

TSharedRef<SWidget> UStateTreeEditingSubsystem::GetStateTreeView(TSharedRef<FStateTreeViewModel> InViewModel, const TSharedRef<FUICommandList>& TreeViewCommandList)
{
	return SNew(SStateTreeView, InViewModel, TreeViewCommandList);
}

TNotNull<UStateTreeEditorData*> UStateTreeEditingSubsystem::GetEditorData(TNotNull<UStateTree*> StateTree)
{
	if (StateTree->EditorData == nullptr)
	{
		ValidateStateTree(StateTree);
	}

	return CastChecked<UStateTreeEditorData>(StateTree->EditorData);
}

UStateTreeEditorData* UStateTreeEditingSubsystem::K2_GetEditorData(UStateTree* StateTree) const
{
	if (StateTree == nullptr)
	{
		return nullptr;
	}

	return GetEditorData(StateTree);
}

TArray<UStateTreeState*> UStateTreeEditingSubsystem::K2_GetStates(UStateTree* StateTree) const
{
	TArray<UStateTreeState*> AllStates;

	UStateTreeEditorData* EditorData = K2_GetEditorData(StateTree);
	if (EditorData == nullptr)
	{
		return AllStates;
	}

	EditorData->VisitHierarchy([&AllStates](UStateTreeState& State, UStateTreeState* /*ParentState*/)
		{
			AllStates.Add(&State);
			return EStateTreeVisitor::Continue;
		});

	return AllStates;
}

void UStateTreeEditingSubsystem::ValidateStateTree(TNotNull<UStateTree*> InStateTree)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UStateTreeEditingSubsystem::ValidateStateTree)

	auto ModifyStateTree = [InStateTree](const bool bPubliclyModified)
		{
			constexpr bool bMarkDirty = false;
			InStateTree->Modify(bMarkDirty);
		};
	auto ModifyState = [&ModifyStateTree](TNotNull<UStateTreeState*> State)
		{
			constexpr bool bMarkDirty = false;
			State->Modify(bMarkDirty);

			constexpr bool bPubliclyModified = false;
			ModifyStateTree(bPubliclyModified);
		};

	auto FixChangedStateLinkName = [&ModifyState](TNotNull<UStateTreeState*> State, FStateTreeStateLink& StateLink, const TMap<FGuid, FName>& IDToName) -> bool
		{
			if (StateLink.ID.IsValid())
			{
				const FName* Name = IDToName.Find(StateLink.ID);
				if (Name == nullptr)
				{
					// Missing link, we'll show these in the UI
					return false;
				}
				if (StateLink.Name != *Name)
				{
					// Name changed, fix!
					ModifyState(State);
					StateLink.Name = *Name;
					return true;
				}
			}
			return false;
		};

	auto ValidateLinkedStates = [&FixChangedStateLinkName](TNotNull<UStateTreeEditorData*> TreeData)
		{
			// Make sure all state links are valid and update the names if needed.

			// Create ID to state name map.
			TMap<FGuid, FName> IDToName;

			TreeData->VisitHierarchy([&IDToName](const UStateTreeState& State, UStateTreeState* /*ParentState*/)
			{
				IDToName.Add(State.ID, State.Name);
				return EStateTreeVisitor::Continue;
			});
		
			// Fix changed names.
			TreeData->VisitHierarchy([&IDToName, FixChangedStateLinkName](UStateTreeState& State, UStateTreeState* /*ParentState*/)
			{
				constexpr bool bMarkDirty = false;
				State.Modify(bMarkDirty);
				if (State.Type == EStateTreeStateType::Linked)
				{
					FixChangedStateLinkName(&State, State.LinkedSubtree, IDToName);
				}
					
				for (FStateTreeTransition& Transition : State.Transitions)
				{
					FixChangedStateLinkName(&State, Transition.State, IDToName);
				}

				return EStateTreeVisitor::Continue;
			});
		};

	auto FixEditorData = [&ModifyStateTree](TNotNull<UStateTree*> StateTree)
	{
		UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree->EditorData);
		// The schema is defined in the EditorData. If we can't find the editor data (probably because the class doesn't exist anymore), then try the compiled schema in the state tree asset.
		TSubclassOf<const UStateTreeSchema> SchemaClass;
		if (EditorData && EditorData->Schema)
		{
			SchemaClass = EditorData->Schema->GetClass();
		}
		else if (StateTree->GetSchema())
		{
			SchemaClass = StateTree->GetSchema()->GetClass();
		}

		UClass* EditorDataClass = SchemaClass.Get() != nullptr 
			? FStateTreeEditorModule::GetModule().GetEditorDataClass(SchemaClass.Get()).Get()
			: UStateTreeEditorData::StaticClass();
		if (EditorData == nullptr)
		{
			EditorData = NewObject<UStateTreeEditorData>(StateTree, EditorDataClass, FName(), RF_Transactional);
			EditorData->AddRootState();
			if (SchemaClass.Get() != nullptr)
			{
				EditorData->Schema = NewObject<UStateTreeSchema>(EditorData, SchemaClass.Get());
			}
			else
			{
				UE_LOGF(LogStateTreeEditor, Error, "The state tree '%ls' does not have a schema.", *StateTree->GetPathName());
			}

			EditorData->EditorBindings.SetBindingsOwner(EditorData);

			constexpr bool bPubliclyModified = true;
			ModifyStateTree(bPubliclyModified);
			StateTree->EditorData = EditorData;
		}
		else if (!EditorData->IsA(EditorDataClass))
		{
			// The current EditorData is not of the correct type. The data needs to be patched by the schema desired editor data subclass.
			UStateTreeEditorData* PreviousEditorData = EditorData;
			EditorData = CastChecked<UStateTreeEditorData>(StaticDuplicateObject(EditorData, StateTree, FName(), RF_Transactional, EditorDataClass));
			if (EditorData->SubTrees.Num() == 0)
			{
				EditorData->AddRootState();
			}

			if (SchemaClass.Get() != nullptr)
			{
				if (EditorData->Schema == nullptr || !EditorData->Schema->IsA(SchemaClass.Get()))
				{
					EditorData->Schema = NewObject<UStateTreeSchema>(EditorData, SchemaClass.Get());
				}
			}
			else
			{
				UE_LOGF(LogStateTreeEditor, Error, "The state tree '%ls' does not have a schema.", *StateTree->GetPathName());
			}


			EditorData->EditorBindings.SetBindingsOwner(EditorData);

			constexpr bool bPubliclyModified = true;
			ModifyStateTree(bPubliclyModified);
			StateTree->EditorData = EditorData;

			// Trash the previous EditorData
			const FString TrashEditorDataName = FString::Printf(TEXT("TRASH_%s"), *PreviousEditorData->GetName());
			UE::StateTree::Compiler::RenameObjectToTransientPackage(PreviousEditorData, TrashEditorDataName);
		}
	};

	auto FixEditorSchema = [&ModifyStateTree](TNotNull<UStateTreeEditorData*> EditorData)
		{
			TSubclassOf<const UStateTreeSchema> SchemaClass = EditorData->Schema ? EditorData->Schema->GetClass() : nullptr;
			if (SchemaClass.Get() == nullptr)
			{
				return;
			}

			TNonNullSubclassOf<UStateTreeEditorSchema> EditorSchemaClass = FStateTreeEditorModule::GetModule().GetEditorSchemaClass(SchemaClass.Get());
			if (EditorData->EditorSchema == nullptr)
			{
				constexpr bool bPubliclyModified = false;
				ModifyStateTree(bPubliclyModified);
				EditorData->EditorSchema = NewObject<UStateTreeEditorSchema>(EditorData, EditorSchemaClass.Get(), FName(), RF_Transactional);
			}
			else if (!EditorData->EditorSchema->IsA(EditorSchemaClass.Get()))
			{
				// The current EditorSchema is not of the correct type. The data needs to be patched by the schema desired editor data subclass.
				UStateTreeEditorSchema* PreviousEditorSchema = EditorData->EditorSchema;
				constexpr bool bPubliclyModified = false;
				ModifyStateTree(bPubliclyModified);
				EditorData->EditorSchema = CastChecked<UStateTreeEditorSchema>(StaticDuplicateObject(PreviousEditorSchema, EditorData, FName(), RF_Transactional, EditorSchemaClass.Get()));
				
				// Trash the previous EditorDataSchema
				const FString TrashEditorSchemaName = FString::Printf(TEXT("TRASH_%s"), *PreviousEditorSchema->GetName());
				UE::StateTree::Compiler::RenameObjectToTransientPackage(PreviousEditorSchema, TrashEditorSchemaName );
			}
		};

	auto RemoveUnusedBindings = [](TNotNull<UStateTreeEditorData*> EditorData)
		{
			EditorData->RemoveInvalidBindings();
		};

	auto UpdateLinkedStateParameters = [](TNotNull<UStateTreeEditorData*> TreeData)
		{
			const EStateTreeVisitor Result = TreeData->VisitHierarchy([](UStateTreeState& State, UStateTreeState* /*ParentState*/)
			{
				if (State.Type == EStateTreeStateType::Linked
					|| State.Type == EStateTreeStateType::LinkedAsset)
				{
					constexpr bool bMarkDirty = false;
					State.Modify(bMarkDirty);
					//@todo detect if the tree is dirty and call ModifyStateTree if modified
					State.UpdateParametersFromLinkedSubtree();
				}
				return EStateTreeVisitor::Continue;
			});
		};

	auto UpdateTransactionalFlags = [](TNotNull<UStateTreeEditorData*> EditorData)
		{
			for (UStateTreeState* SubTree : EditorData->SubTrees)
			{
				TArray<UStateTreeState*> Stack;

				Stack.Add(SubTree);
				while (!Stack.IsEmpty())
				{
					if (UStateTreeState* State = Stack.Pop())
					{
						State->SetFlags(RF_Transactional);

						for (UStateTreeState* ChildState : State->Children)
						{
							Stack.Add(ChildState);
						}
					}
				}
			}
		};

	FixEditorData(InStateTree);
	if (InStateTree->EditorData)
	{
		constexpr bool bMarkDirty = false;
		InStateTree->EditorData->Modify(bMarkDirty);

		UStateTreeEditorData* EditorData = CastChecked<UStateTreeEditorData>(InStateTree->EditorData);
		FixEditorSchema(EditorData);

		// Notify the module, schema, and extension. Use that order to go from the less specific to the more specific.
		{
			FStateTreeEditorModule::GetModule().OnPreValidateStateTree().Broadcast(InStateTree);

			if (EditorData->EditorSchema)
			{
				EditorData->EditorSchema->PreValidate(InStateTree);
			}

			TArray<UStateTreeEditorDataExtension*> LocalExtensions = EditorData->Extensions;
			for (UStateTreeEditorDataExtension* Extension : LocalExtensions)
			{
				if (Extension)
				{
					Extension->PreValidate();
				}
			}
		}

		EditorData->ReparentStates();
		EditorData->FixDuplicateIDs();

		RemoveUnusedBindings(EditorData);
		EditorData->UpdateBindings();
		ValidateLinkedStates(EditorData);
		UpdateLinkedStateParameters(EditorData);
		UpdateTransactionalFlags(EditorData);

		// Notify the module, schema, and extension.
		{
			FStateTreeEditorModule::GetModule().OnValidateStateTree().Broadcast(InStateTree);

			if (EditorData->EditorSchema)
			{
				EditorData->EditorSchema->Validate(InStateTree);
			}

			TArray<UStateTreeEditorDataExtension*> LocalExtensions = EditorData->Extensions;
			for (UStateTreeEditorDataExtension* Extension : LocalExtensions)
			{
				if (Extension)
				{
					Extension->Validate();
				}
			}
		}
	}
}

uint32 UStateTreeEditingSubsystem::CalculateStateTreeHash(TNotNull<const UStateTree*> InStateTree)
{
	uint32 EditorDataHash = 0;
	if (InStateTree->EditorData != nullptr)
	{
		FStateTreeObjectCRC32 Archive;
		EditorDataHash = Archive.Crc32(InStateTree->EditorData, 0);
	}

	return EditorDataHash;
}

void UStateTreeEditingSubsystem::HandlePostGarbageCollect()
{
	// Remove the stale viewmodels
	for (TMap<FObjectKey, TSharedPtr<FStateTreeViewModel>>::TIterator It(StateTreeViewModels); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr())
		{
			It.RemoveCurrent();
		}
		else if (!It.Value() || !It.Value()->GetStateTree())
		{
			It.RemoveCurrent();
		}
	}

	for (auto It = Simulations.CreateIterator(); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr())
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = DebuggerAnalyses.CreateIterator(); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr())
		{
			It.RemoveCurrent();
		}
	}
}

void UStateTreeEditingSubsystem::HandlePostCompile(const UStateTree& InStateTree)
{
	// Notify the UI that something changed. Make sure to not request a new viewmodel. That way, we are not creating new viewmodel when cooking/PIE.
	if (TSharedPtr<FStateTreeViewModel> ViewModel = FindViewModel(&InStateTree))
	{
		ViewModel->NotifyAssetChangedExternally();
	}

	// As on the Simulation tab, compiling any State Tree ends the simulations: a linked asset's compiled data may have changed under them.
	Simulations.Reset();

#if WITH_STATETREE_TRACE_DEBUGGER
	for (const TPair<FObjectKey, TSharedPtr<FStateTreeScriptDebuggerAnalysis>>& Pair : DebuggerAnalyses)
	{
		const FStateTreeScriptDebuggerAnalysis& Analysis = *Pair.Value;
		bool bReadsTree = Analysis.StateTree.Get() == &InStateTree || Analysis.InstanceStateTree.Get() == &InStateTree
			|| Analysis.InstanceLinkedStateTrees.Contains(TWeakObjectPtr<const UStateTree>(&InStateTree));
		if (!bReadsTree && Analysis.StateTree.IsValid())
		{
			// Any of the instances the analysis lists may be selected later.
			const TWeakObjectPtr<const UStateTree> WeakCompiled(&InStateTree);
			bReadsTree = UE::StateTree::Editor::Private::GetDebuggerInstanceDescriptors(Analysis, *Analysis.StateTree).ContainsByPredicate(
				[&WeakCompiled](const TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>& Descriptor)
				{
					return Descriptor->StateTree == WeakCompiled || Descriptor->LinkedStateTrees.Contains(WeakCompiled);
				});
		}
		if (bReadsTree)
		{
			Pair.Value->bTreeCompiledSince = true;
		}
	}
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

namespace UE::StateTree::Editor::Private
{
	FStateTreeEditorNode* GetNode(UStateTree* StateTree, FGuid ID)
	{
		if (!ID.IsValid())
		{
			return nullptr;
		}

		if (StateTree == nullptr)
		{
			return nullptr;
		}

		UStateTreeEditorData* EditorData = UStateTreeEditingSubsystem::GetEditorData(StateTree);
		return EditorData->FindNode(ID);
	}

	/**
	 * Records the objects holding the node's editor data for undo: its state, or the editor data for global nodes and
	 * property functions, and its instance object, if any.
	 */
	void ModifyNodeOwners(UStateTree* StateTree, const FStateTreeEditorNode& EditorNode)
	{
		UStateTreeEditorData* EditorData = UStateTreeEditingSubsystem::GetEditorData(StateTree);
		UObject* NodeOwner = EditorData;
		EditorData->VisitHierarchyNodes([EditorData, &EditorNode, &NodeOwner](const UStateTreeState* State, const FStateTreeBindableStructDesc& Desc, const FStateTreeDataView Value)
			{
				if (Desc.ID != EditorNode.ID)
				{
					return EStateTreeVisitor::Continue;
				}

				// A property function is visited under the state it is bound in, but it is stored in the editor data's bindings.
				if (State && Desc.DataSource != EStateTreeBindableStructSource::PropertyFunction)
				{
					if (UStateTreeState* OwnerState = EditorData->GetMutableStateByID(State->ID))
					{
						NodeOwner = OwnerState;
					}
				}
				return EStateTreeVisitor::Break;
			});
		NodeOwner->Modify();
		if (EditorNode.InstanceObject)
		{
			EditorNode.InstanceObject->Modify();
		}
	}
}

FInstancedStruct UStateTreeEditingSubsystem::K2_GetNodeTemplateData(UStateTree* StateTree, FGuid ID) const
{
	const FStateTreeEditorNode* NodePtr = UE::StateTree::Editor::Private::GetNode(StateTree, ID);
	return NodePtr ? NodePtr->Node : FInstancedStruct();
}

FInstancedStruct UStateTreeEditingSubsystem::K2_GetNodeInstanceData(UStateTree* StateTree, FGuid ID) const
{
	const FStateTreeEditorNode* NodePtr = UE::StateTree::Editor::Private::GetNode(StateTree, ID);
	return NodePtr ? NodePtr->Instance : FInstancedStruct();
}

UObject* UStateTreeEditingSubsystem::K2_GetNodeInstanceObject(UStateTree* StateTree, FGuid ID) const
{
	const FStateTreeEditorNode* NodePtr = UE::StateTree::Editor::Private::GetNode(StateTree, ID);
	return NodePtr ? NodePtr->InstanceObject : nullptr;
}

FInstancedStruct UStateTreeEditingSubsystem::K2_GetNodeExecutionRuntimeData(UStateTree* StateTree, FGuid ID) const
{
	const FStateTreeEditorNode* NodePtr = UE::StateTree::Editor::Private::GetNode(StateTree, ID);
	return NodePtr ? NodePtr->ExecutionRuntimeData : FInstancedStruct();
}

UObject* UStateTreeEditingSubsystem::K2_GetNodeExecutionRuntimeObject(UStateTree* StateTree, FGuid ID) const
{
	const FStateTreeEditorNode* NodePtr = UE::StateTree::Editor::Private::GetNode(StateTree, ID);
	return NodePtr ? NodePtr->ExecutionRuntimeDataObject : nullptr;
}

bool UStateTreeEditingSubsystem::K2_SetNodeTemplateData(UStateTree* StateTree, FGuid ID, const FInstancedStruct& NodeData)
{
	FStateTreeEditorNode* NodePtr = UE::StateTree::Editor::Private::GetNode(StateTree, ID);
	if (NodePtr  == nullptr)
	{
		return false;
	}

	if (NodePtr->Node.GetScriptStruct() != NodeData.GetScriptStruct())
	{
		return false;
	}

	UE::StateTree::Editor::Private::ModifyNodeOwners(StateTree, *NodePtr);
	NodePtr->Node = NodeData;
	return true;
}

bool UStateTreeEditingSubsystem::K2_SetNodeInstanceData(UStateTree* StateTree, FGuid ID, const FInstancedStruct& InstanceData)
{
	FStateTreeEditorNode* NodePtr = UE::StateTree::Editor::Private::GetNode(StateTree, ID);
	if (NodePtr == nullptr)
	{
		return false;
	}

	if (NodePtr->Instance.GetScriptStruct() != InstanceData.GetScriptStruct())
	{
		return false;
	}

	UE::StateTree::Editor::Private::ModifyNodeOwners(StateTree, *NodePtr);
	NodePtr->Instance = InstanceData;
	return true;
}

bool UStateTreeEditingSubsystem::K2_SetNodeExecutionRuntimeData(UStateTree* StateTree, FGuid ID, const FInstancedStruct& ExecutionRuntimeData)
{
	FStateTreeEditorNode* NodePtr = UE::StateTree::Editor::Private::GetNode(StateTree, ID);
	if (NodePtr == nullptr)
	{
		return false;
	}

	if (NodePtr->ExecutionRuntimeData.GetScriptStruct() != ExecutionRuntimeData.GetScriptStruct())
	{
		return false;
	}

	UE::StateTree::Editor::Private::ModifyNodeOwners(StateTree, *NodePtr);
	NodePtr->ExecutionRuntimeData = ExecutionRuntimeData;
	return true;
}
namespace UE::StateTree::Editor::Private
{
	template<typename NodeBaseType>
	FStateTreeEditorNode* GetNodeOfType(UStateTree* StateTree, FGuid ID, const TCHAR* NodeKind)
	{
		FStateTreeEditorNode* NodePtr = GetNode(StateTree, ID);
		if (NodePtr == nullptr || NodePtr->GetNode().GetPtr<NodeBaseType>() == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a %s in State Tree '%s'."), *ID.ToString(), NodeKind, *GetNameSafe(StateTree)));
			return nullptr;
		}
		return NodePtr;
	}

	FStateTreeEditorNode* GetTaskNode(UStateTree* StateTree, FGuid TaskID)
	{
		return GetNodeOfType<FStateTreeTaskBase>(StateTree, TaskID, TEXT("task"));
	}

	FStateTreeEditorNode* GetConditionNode(UStateTree* StateTree, FGuid ConditionID)
	{
		return GetNodeOfType<FStateTreeConditionBase>(StateTree, ConditionID, TEXT("condition"));
	}
}

bool UStateTreeEditingSubsystem::IsTaskConsideredForCompletion(UStateTree* StateTree, FGuid TaskID) const
{
	const FStateTreeEditorNode* TaskNode = UE::StateTree::Editor::Private::GetTaskNode(StateTree, TaskID);
	return TaskNode != nullptr && UE::StateTreeEditor::EditorNodeUtils::IsTaskConsideredForCompletion(*TaskNode);
}

bool UStateTreeEditingSubsystem::CanEditTaskConsideredForCompletion(UStateTree* StateTree, FGuid TaskID) const
{
	const FStateTreeEditorNode* TaskNode = UE::StateTree::Editor::Private::GetTaskNode(StateTree, TaskID);
	return TaskNode != nullptr && UE::StateTreeEditor::EditorNodeUtils::CanSetTaskConsideredForCompletion(*TaskNode);
}

void UStateTreeEditingSubsystem::SetTaskConsideredForCompletion(UStateTree* StateTree, FGuid TaskID, bool bConsideredForCompletion)
{
	using namespace UE::StateTreeEditor;

	FStateTreeEditorNode* TaskNode = UE::StateTree::Editor::Private::GetTaskNode(StateTree, TaskID);
	if (TaskNode == nullptr)
	{
		return;
	}

	if (!EditorNodeUtils::IsTaskEnabled(*TaskNode))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Task '%s' in State Tree '%s' is disabled; enable it before changing its completion setting."), *TaskID.ToString(), *GetNameSafe(StateTree)));
		return;
	}

	if (!EditorNodeUtils::CanSetTaskConsideredForCompletion(*TaskNode))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Task '%s' in State Tree '%s' does not let its completion setting be changed."), *TaskID.ToString(), *GetNameSafe(StateTree)));
		return;
	}

	if (EditorNodeUtils::IsTaskConsideredForCompletion(*TaskNode) == bConsideredForCompletion)
	{
		return;
	}

	UE::StateTree::Editor::Private::ModifyNodeOwners(StateTree, *TaskNode);
	EditorNodeUtils::SetTaskConsideredForCompletion(*TaskNode, bConsideredForCompletion);
	MarkAsModified(StateTree);
}

bool UStateTreeEditingSubsystem::IsTaskEnabled(UStateTree* StateTree, FGuid TaskID) const
{
	const FStateTreeEditorNode* TaskNode = UE::StateTree::Editor::Private::GetTaskNode(StateTree, TaskID);
	return TaskNode != nullptr && UE::StateTreeEditor::EditorNodeUtils::IsTaskEnabled(*TaskNode);
}

void UStateTreeEditingSubsystem::SetTaskEnabled(UStateTree* StateTree, FGuid TaskID, bool bEnabled)
{
	FStateTreeEditorNode* TaskNode = UE::StateTree::Editor::Private::GetTaskNode(StateTree, TaskID);
	if (TaskNode == nullptr)
	{
		return;
	}

	if (UE::StateTreeEditor::EditorNodeUtils::IsTaskEnabled(*TaskNode) == bEnabled)
	{
		return;
	}

	UE::StateTree::Editor::Private::ModifyNodeOwners(StateTree, *TaskNode);
	UE::StateTreeEditor::EditorNodeUtils::SetTaskEnabled(*TaskNode, bEnabled);
	MarkAsModified(StateTree);
}

EStateTreeConditionEvaluationMode UStateTreeEditingSubsystem::GetConditionEvaluationMode(UStateTree* StateTree, FGuid ConditionID) const
{
	const FStateTreeEditorNode* ConditionNode = UE::StateTree::Editor::Private::GetConditionNode(StateTree, ConditionID);
	return ConditionNode ? UE::StateTreeEditor::EditorNodeUtils::GetConditionEvaluationMode(*ConditionNode) : EStateTreeConditionEvaluationMode::Evaluated;
}

void UStateTreeEditingSubsystem::SetConditionEvaluationMode(UStateTree* StateTree, FGuid ConditionID, EStateTreeConditionEvaluationMode EvaluationMode)
{
	FStateTreeEditorNode* ConditionNode = UE::StateTree::Editor::Private::GetConditionNode(StateTree, ConditionID);
	if (ConditionNode == nullptr)
	{
		return;
	}

	if (UE::StateTreeEditor::EditorNodeUtils::GetConditionEvaluationMode(*ConditionNode) == EvaluationMode)
	{
		return;
	}

	UE::StateTree::Editor::Private::ModifyNodeOwners(StateTree, *ConditionNode);
	UE::StateTreeEditor::EditorNodeUtils::SetConditionEvaluationMode(*ConditionNode, EvaluationMode);
	MarkAsModified(StateTree);
}

void UStateTreeEditingSubsystem::StartDebuggerTraces()
{
	IStateTreeModule& StateTreeModule = IStateTreeModule::Get();
	if (StateTreeModule.IsTracing())
	{
		return;
	}

	int32 TraceId = 0;
	StateTreeModule.StartTraces(TraceId);
	if (!StateTreeModule.IsTracing())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("State Tree debugger traces could not be started: no trace connection was made. Commandlets and builds without State Tree tracing cannot record them."));
	}
}

void UStateTreeEditingSubsystem::StopDebuggerTraces()
{
	IStateTreeModule::Get().StopTraces();
}

bool UStateTreeEditingSubsystem::AreDebuggerTracesEnabled() const
{
	return IStateTreeModule::Get().IsTracing();
}

namespace UE::StateTree::Editor::Private
{
#if WITH_STATETREE_TRACE_DEBUGGER
	UStateTreeEditorData* GetBreakpointTreeEditorData(UStateTree* StateTree)
	{
		if (StateTree == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
			return nullptr;
		}
		return UStateTreeEditingSubsystem::GetEditorData(StateTree);
	}

	/** @return whether ElementID is a state, task or transition in the tree that takes BreakpointType. */
	bool CanHaveBreakpoint(const UStateTree& StateTree, UStateTreeEditorData& EditorData, const FGuid ElementID, const EStateTreeBreakpointType BreakpointType)
	{
		const TCHAR* ElementKind = nullptr;
		bool bIsTransition = false;
		if (EditorData.GetStateByID(ElementID) != nullptr)
		{
			ElementKind = TEXT("State");
		}
		else if (const FStateTreeEditorNode* Node = EditorData.FindNode(ElementID); Node != nullptr && Node->GetNode().GetPtr<FStateTreeTaskBase>() != nullptr)
		{
			ElementKind = TEXT("Task");
		}
		else
		{
			EditorData.VisitHierarchy([ElementID, &bIsTransition](const UStateTreeState& State, const UStateTreeState*)
				{
					bIsTransition = State.GetTransitionByID(ElementID) != nullptr;
					return bIsTransition ? EStateTreeVisitor::Break : EStateTreeVisitor::Continue;
				});
			ElementKind = bIsTransition ? TEXT("Transition") : nullptr;
		}

		if (ElementKind == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a state, task or transition in State Tree '%s'."), *ElementID.ToString(), *StateTree.GetName()));
			return false;
		}

		const bool bTypeAllowed = bIsTransition
			? BreakpointType == EStateTreeBreakpointType::OnTransition
			: BreakpointType == EStateTreeBreakpointType::OnEnter || BreakpointType == EStateTreeBreakpointType::OnExit;
		if (!bTypeAllowed)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s '%s' in State Tree '%s' takes only %s breakpoints; got %s."),
				ElementKind, *ElementID.ToString(), *StateTree.GetName(), bIsTransition ? TEXT("OnTransition") : TEXT("OnEnter and OnExit"),
				*StaticEnum<EStateTreeBreakpointType>()->GetNameStringByValue(static_cast<int64>(BreakpointType))));
			return false;
		}
		return true;
	}
#else
	void RaiseBreakpointsUnavailable()
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Breakpoints need the State Tree debugger, which this build does not include."));
	}
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

void UStateTreeEditingSubsystem::AddBreakpoint(UStateTree* StateTree, FGuid ElementID, EStateTreeBreakpointType BreakpointType)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	using namespace UE::StateTree::Editor::Private;

	UStateTreeEditorData* EditorData = GetBreakpointTreeEditorData(StateTree);
	if (EditorData == nullptr || !CanHaveBreakpoint(*StateTree, *EditorData, ElementID, BreakpointType) || EditorData->HasBreakpoint(ElementID, BreakpointType))
	{
		return;
	}

	const FScopedTransaction Transaction(NSLOCTEXT("StateTreeEditor", "AddBreakpoint", "Add Breakpoint"));
	EditorData->Modify(/*bAlwaysMarkDirty*/false);
	EditorData->AddBreakpoint(ElementID, BreakpointType);
#else
	UE::StateTree::Editor::Private::RaiseBreakpointsUnavailable();
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

void UStateTreeEditingSubsystem::RemoveBreakpoint(UStateTree* StateTree, FGuid ElementID, EStateTreeBreakpointType BreakpointType)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	using namespace UE::StateTree::Editor::Private;

	// A listed breakpoint is removed even when its element was deleted, since deleting an element leaves its breakpoints behind.
	UStateTreeEditorData* EditorData = GetBreakpointTreeEditorData(StateTree);
	if (EditorData == nullptr)
	{
		return;
	}
	if (!EditorData->HasBreakpoint(ElementID, BreakpointType))
	{
		CanHaveBreakpoint(*StateTree, *EditorData, ElementID, BreakpointType);
		return;
	}

	const FScopedTransaction Transaction(NSLOCTEXT("StateTreeEditor", "RemoveBreakpoint", "Remove Breakpoint"));
	EditorData->Modify(/*bAlwaysMarkDirty*/false);
	EditorData->RemoveBreakpoint(ElementID, BreakpointType);
#else
	UE::StateTree::Editor::Private::RaiseBreakpointsUnavailable();
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

void UStateTreeEditingSubsystem::RemoveAllBreakpoints(UStateTree* StateTree)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	UStateTreeEditorData* EditorData = UE::StateTree::Editor::Private::GetBreakpointTreeEditorData(StateTree);
	if (EditorData == nullptr || EditorData->Breakpoints.IsEmpty())
	{
		return;
	}

	const FScopedTransaction Transaction(NSLOCTEXT("StateTreeEditor", "RemoveAllBreakpoints", "Remove All Breakpoints"));
	EditorData->Modify(/*bAlwaysMarkDirty*/false);
	EditorData->RemoveAllBreakpoints();
#else
	UE::StateTree::Editor::Private::RaiseBreakpointsUnavailable();
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

bool UStateTreeEditingSubsystem::HasBreakpoint(UStateTree* StateTree, FGuid ElementID, EStateTreeBreakpointType BreakpointType) const
{
#if WITH_STATETREE_TRACE_DEBUGGER
	using namespace UE::StateTree::Editor::Private;

	UStateTreeEditorData* EditorData = GetBreakpointTreeEditorData(StateTree);
	if (EditorData == nullptr)
	{
		return false;
	}
	if (EditorData->HasBreakpoint(ElementID, BreakpointType))
	{
		return true;
	}
	CanHaveBreakpoint(*StateTree, *EditorData, ElementID, BreakpointType);
	return false;
#else
	UE::StateTree::Editor::Private::RaiseBreakpointsUnavailable();
	return false;
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

TArray<FStateTreeEditorBreakpoint> UStateTreeEditingSubsystem::GetBreakpoints(UStateTree* StateTree) const
{
#if WITH_STATETREE_TRACE_DEBUGGER
	const UStateTreeEditorData* EditorData = UE::StateTree::Editor::Private::GetBreakpointTreeEditorData(StateTree);
	return EditorData != nullptr ? EditorData->Breakpoints : TArray<FStateTreeEditorBreakpoint>();
#else
	UE::StateTree::Editor::Private::RaiseBreakpointsUnavailable();
	return {};
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

void UStateTreeEditingSubsystem::ResumeDebuggerAnalysis(UStateTree* StateTree)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return;
	}

	// The debugger window shows the debugger of the tree's view model.
	const TSharedPtr<FStateTreeViewModel> ViewModel = FindViewModel(StateTree);
	if (!ViewModel.IsValid() || !ViewModel->GetDebugger()->IsAnalysisSessionPaused() || !ViewModel->GetDebugger()->HasHitBreakpoint())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The debugger of State Tree '%s' is not stopped at a breakpoint."), *StateTree->GetName()));
		return;
	}

	// As SStateTreeDebuggerView::ResumeDebuggerAnalysis.
	ViewModel->GetDebugger()->ResumeSessionAnalysis();
	if (GEditor != nullptr && FPlayWorldCommandCallbacks::HasPlayWorldAndPaused())
	{
		FPlayWorldCommandCallbacks::ResumePlaySession_Clicked();
	}
#else
	UKismetSystemLibrary::RaiseScriptError(TEXT("This build has no State Tree debugger."));
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

namespace UE::StateTree::Editor::Private
{
	void RaiseDebuggerUnavailable()
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("This build has no State Tree debugger, so traces cannot be analysed."));
	}

#if WITH_STATETREE_TRACE_DEBUGGER
	/** @return the rows the debugger's frame details show under an event: its node's recorded data, one property per row, then its debug text. */
	TArray<FString> MakeEventDetails(const FStateTreeTraceEventVariantType& Event)
	{
		FString InstanceDataAsString;
		FString DebugText;
		Visit([&InstanceDataAsString, &DebugText](const auto& TypedEvent)
			{
				InstanceDataAsString = TypedEvent.GetDataAsText();
				DebugText = TypedEvent.GetDebugText();
			}, Event);

		// The same parsing as SFrameEventsView::GenerateElementsForProperties.
		TArray<FString> Details;
		auto AddProperty = [&Details](const FStringView Line, const int32 NestedCount)
			{
				constexpr int32 Indent = 4;
				// A parenthesis inside a quoted value miscounts the nesting, so it can go below zero.
				FString Detail = FString::ChrN(FMath::Max(NestedCount, 0) * Indent, TEXT(' '));
				Detail.Append(Line);
				Detail.ReplaceInline(TEXT("="), TEXT(" = "));
				Detail.ReplaceInline(TEXT("\""), TEXT(""));
				Details.Add(MoveTemp(Detail));
			};
		if (!InstanceDataAsString.IsEmpty())
		{
			if (InstanceDataAsString.StartsWith(TEXT("(")) && InstanceDataAsString.EndsWith(TEXT(")")))
			{
				const FStringView View(GetData(InstanceDataAsString) + 1, InstanceDataAsString.Len() - 2);
				const TCHAR* ViewIt = View.GetData();
				const TCHAR* const ViewEnd = ViewIt + View.Len();
				const TCHAR* NextToken = ViewIt;
				int32 NestedCount = 0;
				for (; ViewIt != ViewEnd; ++ViewIt)
				{
					int32 LocalNestedCount = 0;
					if (*ViewIt == TCHAR('('))
					{
						LocalNestedCount++;
					}
					else if (*ViewIt == TCHAR(')'))
					{
						LocalNestedCount--;
					}
					else if (*ViewIt != TCHAR(','))
					{
						continue;
					}

					if (ViewIt != NextToken)
					{
						AddProperty(FStringView(NextToken, UE_PTRDIFF_TO_INT32(ViewIt - NextToken)), NestedCount);
					}
					NextToken = ViewIt + 1;
					NestedCount += LocalNestedCount;
				}
				if (ViewIt != NextToken)
				{
					AddProperty(FStringView(NextToken, UE_PTRDIFF_TO_INT32(ViewIt - NextToken)), NestedCount);
				}
			}
			else
			{
				const TCHAR* Buffer = *InstanceDataAsString;
				FParse::Next(&Buffer);
				FString Line;
				while (FParse::Line(&Buffer, Line))
				{
					const TCHAR* LineText = *Line;
					if (!FParse::Command(&LineText, TEXT("BEGIN OBJECT")) && !FParse::Command(&LineText, TEXT("END OBJECT")))
					{
						AddProperty(LineText, 0);
					}
				}
			}
		}
		if (!DebugText.IsEmpty())
		{
			Details.Add(DebugText);
		}
		return Details;
	}

	FStateTreeDebuggerFrame MakeDebuggerFrame(const FStateTreeScriptDebuggerAnalysis& Analysis)
	{
		using namespace UE::StateTreeDebugger;

		FStateTreeDebuggerFrame Frame;
		Frame.TraceID = Analysis.TraceID;
		Frame.Time = Analysis.ScrubTime;
		Frame.LastRecordedTime = Analysis.LastRecordedTime;

		const FInstanceEventCollection& Collection = Analysis.EventCollection;
		if (Collection.IsInvalid())
		{
			return Frame;
		}
		Frame.InstanceID = static_cast<int64>(Collection.InstanceId.ToUint64());

		const FScrubState& ScrubState = Analysis.ScrubState;
		if (ScrubState.IsPointingToValidActiveStates())
		{
			const int32 ActiveStatesEventIndex = Collection.ActiveStatesChanges[ScrubState.GetActiveStatesIndex()].EventIndex;
			if (const FStateTreeTraceActiveStatesEvent* ActiveStatesEvent = Collection.Events[ActiveStatesEventIndex].TryGet<FStateTreeTraceActiveStatesEvent>())
			{
				for (const FStateTreeTraceActiveStates::FAssetActiveStates& AssetStates : ActiveStatesEvent->ActiveStates.PerAssetStates)
				{
					const UStateTree* AssetStateTree = AssetStates.WeakStateTree.Get();
					if (AssetStateTree == nullptr)
					{
						continue;
					}
					for (const FStateTreeStateHandle StateHandle : AssetStates.ActiveStates)
					{
						FStateTreeDebuggerActiveState& ActiveState = Frame.ActiveStates.AddDefaulted_GetRef();
						ActiveState.StateTree = AssetStateTree;
						ActiveState.StateID = AssetStateTree->GetStateIdFromHandle(StateHandle);
						if (const FCompactStateTreeState* State = AssetStateTree->GetStateFromHandle(StateHandle))
						{
							ActiveState.StateName = State->Name;
						}
					}
				}
			}
		}

		const int32 SpanIndex = ScrubState.GetFrameSpanIndex();
		if (!ScrubState.IsInBounds() || !Collection.FrameSpans.IsValidIndex(SpanIndex))
		{
			return Frame;
		}
		const FFrameSpan& Span = Collection.FrameSpans[SpanIndex];
		if (Frame.Time < Span.GetWorldTimeStart() || Frame.Time > Span.GetWorldTimeEnd())
		{
			return Frame;
		}

		// The same walk as the frame details of the Rewind Debugger's State Tree track (SFrameEventsView::RequestRefresh): the frame's
		// events nest in the scopes that states and update phases open, a scope left with nothing in it is dropped, and each event is
		// described with the tree of the execution frame it belongs to.
		const UStateTree* EventStateTree = Analysis.InstanceStateTree.Get();
		const int32 EndEventIndex = Collection.FrameSpans.IsValidIndex(SpanIndex + 1) ? Collection.FrameSpans[SpanIndex + 1].EventIdx : Collection.Events.Num();
		TArray<int32, TInlineAllocator<8>> OpenScopeRows;
		for (int32 EventIndex = Span.EventIdx; EventIndex < EndEventIndex; ++EventIndex)
		{
			const FStateTreeTraceEventVariantType& Event = Collection.Events[EventIndex];
			if (const FStateTreeTraceInstanceFrameEvent* FrameEvent = Event.TryGet<FStateTreeTraceInstanceFrameEvent>())
			{
				EventStateTree = FrameEvent->WeakStateTree.Get();
				continue;
			}

			bool bOpensScope = false;
			bool bClosesScope = false;
			if (const FStateTreeTraceStateEvent* StateEvent = Event.TryGet<FStateTreeTraceStateEvent>())
			{
				bOpensScope = StateEvent->EventType == EStateTreeTraceEventType::OnEntering
					|| StateEvent->EventType == EStateTreeTraceEventType::OnExiting
					|| StateEvent->EventType == EStateTreeTraceEventType::Push;
				bClosesScope = StateEvent->EventType == EStateTreeTraceEventType::OnEntered
					|| StateEvent->EventType == EStateTreeTraceEventType::OnExited
					|| StateEvent->EventType == EStateTreeTraceEventType::Pop;
			}
			else if (const FStateTreeTracePhaseEvent* PhaseEvent = Event.TryGet<FStateTreeTracePhaseEvent>())
			{
				bOpensScope = PhaseEvent->EventType == EStateTreeTraceEventType::Push;
				bClosesScope = PhaseEvent->EventType == EStateTreeTraceEventType::Pop;
			}

			if (bClosesScope)
			{
				if (!OpenScopeRows.IsEmpty())
				{
					const int32 ScopeRow = OpenScopeRows.Pop();
					if (ScopeRow != INDEX_NONE && ScopeRow == Frame.Events.Num() - 1 && Frame.Events[ScopeRow].Details.IsEmpty())
					{
						Frame.Events.RemoveAt(ScopeRow);
					}
				}
				continue;
			}

			// The frame details assert on an event without a tree; skip it, keeping the scopes balanced.
			if (EventStateTree == nullptr)
			{
				if (bOpensScope)
				{
					OpenScopeRows.Push(INDEX_NONE);
				}
				continue;
			}

			FStateTreeDebuggerEvent& Row = Frame.Events.AddDefaulted_GetRef();
			Row.Depth = OpenScopeRows.Num();
			Visit([EventStateTree, &Row](const auto& TypedEvent)
				{
					Row.Text = TypedEvent.ToFullString(*EventStateTree);
				}, Event);
			Row.Details = MakeEventDetails(Event);
			if (bOpensScope)
			{
				OpenScopeRows.Push(Frame.Events.Num() - 1);
			}
		}
		return Frame;
	}

	/** Reads the selected instance's events recorded since the last read, as the Rewind Debugger's State Tree track does on update. */
	void SyncDebuggerAnalysis(FStateTreeScriptDebuggerAnalysis& Analysis)
	{
		if (Analysis.EventCollection.IsInvalid())
		{
			return;
		}

		double Duration = 0.;
		{
			TraceServices::FAnalysisSessionReadScope SessionReadScope(*Analysis.Session);
			Duration = Analysis.Session->GetDurationSeconds();

			// ReadTrace reads up to the game frame at that time and would pass on an unset frame when there is none yet.
			TraceServices::FFrame Frame;
			if (!TraceServices::ReadFrameProvider(*Analysis.Session).GetFrameFromTime(TraceFrameType_Game, Duration, Frame))
			{
				return;
			}
		}
		const int32 EventCountBefore = Analysis.EventCollection.Events.Num();
		UE::StateTreeDebugger::ReadTrace(*Analysis.Session, Duration, &Analysis, UE::StateTreeDebugger::FTraceFilter(Analysis.EventCollection.InstanceId), Analysis.LastTraceReadTime);

		// The scrub state's indices are computed for the events read so far.
		if (Analysis.EventCollection.Events.Num() != EventCountBefore || !Analysis.ScrubState.IsInBounds())
		{
			Analysis.ScrubState.SetScrubTime(Analysis.ScrubTime, /*bForceRefresh*/true);
		}
	}

	/** @return an analysis session of the live trace in the trace store, as the State Tree debugger starts one, or null. */
	TSharedPtr<const TraceServices::IAnalysisSession> StartLiveTraceSession(const int64 TraceID)
	{
		UE::Trace::FStoreClient* StoreClient = IStateTreeModule::Get().GetStoreClient();
		if (StoreClient == nullptr || TraceID < 0 || TraceID > MAX_uint32)
		{
			return nullptr;
		}
		const uint32 StoreTraceId = static_cast<uint32>(TraceID);
		if (StoreClient->GetSessionInfoByTraceId(StoreTraceId) == nullptr)
		{
			return nullptr;
		}
		UE::Trace::FStoreClient::FTraceData TraceData = StoreClient->ReadTrace(StoreTraceId);
		if (!TraceData)
		{
			return nullptr;
		}

		const UE::Trace::FStoreClient::FStatus* StoreStatus = StoreClient->GetStatus();
		if (StoreStatus == nullptr)
		{
			return nullptr;
		}
		FString TraceName(StoreStatus->GetStoreDir());
		if (const UE::Trace::FStoreClient::FTraceInfo* TraceInfo = StoreClient->GetTraceInfoById(StoreTraceId))
		{
			FString Name(TraceInfo->GetName());
			if (!Name.EndsWith(TEXT(".utrace")))
			{
				Name += TEXT(".utrace");
			}
			TraceName = FPaths::Combine(TraceName, Name);
			FPaths::NormalizeFilename(TraceName);
		}

		ITraceServicesModule& TraceServicesModule = FModuleManager::LoadModuleChecked<ITraceServicesModule>("TraceServices");
		const TSharedPtr<TraceServices::IAnalysisService> AnalysisService = TraceServicesModule.GetAnalysisService();
		return AnalysisService.IsValid() ? AnalysisService->StartAnalysis(StoreTraceId, *TraceName, MoveTemp(TraceData)) : nullptr;
	}

	/** @return an analysis session of a saved trace file, as opening a recording in the Rewind Debugger starts one, or null. */
	TSharedPtr<const TraceServices::IAnalysisSession> StartTraceFileSession(const FString& TraceFilePath)
	{
		ITraceServicesModule& TraceServicesModule = FModuleManager::LoadModuleChecked<ITraceServicesModule>("TraceServices");
		const TSharedPtr<TraceServices::IAnalysisService> AnalysisService = TraceServicesModule.GetAnalysisService();
		return AnalysisService.IsValid() ? AnalysisService->StartAnalysis(*TraceFilePath) : nullptr;
	}

	/** @return the recorded instances that run StateTree or use it as a linked asset. */
	TArray<TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>> GetDebuggerInstanceDescriptors(const FStateTreeScriptDebuggerAnalysis& Analysis, const UStateTree& StateTree)
	{
		TArray<TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>> Result;
		const IStateTreeTraceProvider* Provider = Analysis.Session->ReadProvider<IStateTreeTraceProvider>(FStateTreeTraceProvider::ProviderName);
		if (Provider == nullptr)
		{
			return Result;
		}

		// The analysis thread adds instances and sets their lifetimes; copy them under the provider's lock.
		TraceServices::FProviderReadScopeLock ProviderReadScope(*Provider);
		TArray<const TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>> Descriptors;
		Provider->GetInstances(Descriptors);
		for (const TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>& Descriptor : Descriptors)
		{
			if (Descriptor->StateTree.Get() == &StateTree || Descriptor->LinkedStateTrees.Contains(TWeakObjectPtr<const UStateTree>(&StateTree)))
			{
				Result.Add(MakeShared<const UE::StateTreeDebugger::FInstanceDescriptor>(Descriptor.Get()));
			}
		}
		return Result;
	}
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

FStateTreeScriptDebuggerAnalysis* UStateTreeEditingSubsystem::FindDebuggerAnalysis(UStateTree* StateTree)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return nullptr;
	}
	const TSharedPtr<FStateTreeScriptDebuggerAnalysis>* Found = DebuggerAnalyses.Find(FObjectKey(StateTree));
	if (Found == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State Tree '%s' has no trace analysis; start one with StartDebuggerAnalysis."), *StateTree->GetName()));
		return nullptr;
	}
	if ((*Found)->bTreeCompiledSince)
	{
		// The recorded state and node indices are read against the trees' compiled data, which the compile may have changed.
		DebuggerAnalyses.Remove(FObjectKey(StateTree));
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("A State Tree that the trace analysis of '%s' reads was compiled since the analysis started; start a new one."),
			*StateTree->GetName()));
		return nullptr;
	}
	return Found->Get();
#else
	UE::StateTree::Editor::Private::RaiseDebuggerUnavailable();
	return nullptr;
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

TArray<FStateTreeDebuggerTrace> UStateTreeEditingSubsystem::GetDebuggerTraces() const
{
	TArray<FStateTreeDebuggerTrace> Result;
#if WITH_STATETREE_TRACE_DEBUGGER
	// The State Tree debugger's own listing of the trace store's live sessions, with each trace's session metadata.
	const FStateTreeDebugger Lister;
	TArray<FStateTreeDebugger::FTraceDescriptor> Descriptors;
	Lister.GetLiveTraces(Descriptors);
	Result.Reserve(Descriptors.Num());
	for (const FStateTreeDebugger::FTraceDescriptor& Descriptor : Descriptors)
	{
		FStateTreeDebuggerTrace& Trace = Result.AddDefaulted_GetRef();
		Trace.TraceID = Descriptor.TraceId;
		Trace.Name = Descriptor.Name;
		Trace.Description = FStateTreeDebugger::DescribeTrace(Descriptor).ToString();
		Trace.Platform = Descriptor.SessionInfo.Platform;
		Trace.AppName = Descriptor.SessionInfo.AppName;
		Trace.TargetType = LexToString(Descriptor.SessionInfo.TargetType);
	}
#else
	UE::StateTree::Editor::Private::RaiseDebuggerUnavailable();
#endif // WITH_STATETREE_TRACE_DEBUGGER
	return Result;
}

void UStateTreeEditingSubsystem::StartDebuggerAnalysis(UStateTree* StateTree, const int64 TraceID)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return;
	}

	const TSharedPtr<const TraceServices::IAnalysisSession> Session = UE::StateTree::Editor::Private::StartLiveTraceSession(TraceID);
	if (!Session.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No live trace has ID %lld; list the traces with GetDebuggerTraces."), TraceID));
		return;
	}

	const TSharedRef<FStateTreeScriptDebuggerAnalysis> Analysis = MakeShared<FStateTreeScriptDebuggerAnalysis>();
	Analysis->Session = Session;
	Analysis->TraceID = TraceID;
	Analysis->StateTree.Reset(StateTree);
	DebuggerAnalyses.Add(FObjectKey(StateTree), Analysis);
#else
	UE::StateTree::Editor::Private::RaiseDebuggerUnavailable();
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

void UStateTreeEditingSubsystem::StartDebuggerAnalysisFromFile(UStateTree* StateTree, const FString& TraceFilePath)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return;
	}

	FString FullPath = FPaths::ConvertRelativePathToFull(TraceFilePath);
	FPaths::NormalizeFilename(FullPath);
	if (TraceFilePath.IsEmpty() || !FPaths::FileExists(FullPath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No trace file at '%s'."), *TraceFilePath));
		return;
	}

	const TSharedPtr<const TraceServices::IAnalysisSession> Session = UE::StateTree::Editor::Private::StartTraceFileSession(FullPath);
	if (!Session.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Trace file '%s' could not be analysed."), *TraceFilePath));
		return;
	}

	const TSharedRef<FStateTreeScriptDebuggerAnalysis> Analysis = MakeShared<FStateTreeScriptDebuggerAnalysis>();
	Analysis->Session = Session;
	Analysis->TraceFilePath = FullPath;
	Analysis->StateTree.Reset(StateTree);
	DebuggerAnalyses.Add(FObjectKey(StateTree), Analysis);
#else
	UE::StateTree::Editor::Private::RaiseDebuggerUnavailable();
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

void UStateTreeEditingSubsystem::StopDebuggerAnalysis(UStateTree* StateTree)
{
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return;
	}
	DebuggerAnalyses.Remove(FObjectKey(StateTree));
}

TArray<FStateTreeDebuggerInstance> UStateTreeEditingSubsystem::GetDebuggerInstances(UStateTree* StateTree)
{
	TArray<FStateTreeDebuggerInstance> Result;
#if WITH_STATETREE_TRACE_DEBUGGER
	FStateTreeScriptDebuggerAnalysis* Analysis = FindDebuggerAnalysis(StateTree);
	if (Analysis == nullptr)
	{
		return Result;
	}

	for (const TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>& Descriptor : UE::StateTree::Editor::Private::GetDebuggerInstanceDescriptors(*Analysis, *StateTree))
	{
		FStateTreeDebuggerInstance& Instance = Result.AddDefaulted_GetRef();
		Instance.InstanceID = static_cast<int64>(Descriptor->Id.ToUint64());
		Instance.Name = Descriptor->Name;
		Instance.StateTree = Descriptor->StateTree.Get();
		Instance.StartTime = Descriptor->Lifetime.HasLowerBound() ? Descriptor->Lifetime.GetLowerBoundValue() : 0.;
		Instance.bActive = Descriptor->IsInstanceActive();
		Instance.EndTime = !Instance.bActive && Descriptor->Lifetime.HasUpperBound() ? Descriptor->Lifetime.GetUpperBoundValue() : 0.;
	}
#else
	UE::StateTree::Editor::Private::RaiseDebuggerUnavailable();
#endif // WITH_STATETREE_TRACE_DEBUGGER
	return Result;
}

FStateTreeDebuggerFrame UStateTreeEditingSubsystem::SelectDebuggerInstance(UStateTree* StateTree, const int64 InstanceID)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	FStateTreeScriptDebuggerAnalysis* Analysis = FindDebuggerAnalysis(StateTree);
	if (Analysis == nullptr)
	{
		return {};
	}

	const FStateTreeInstanceDebugId InstanceId(static_cast<uint64>(InstanceID));
	const TArray<TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>> Descriptors = UE::StateTree::Editor::Private::GetDebuggerInstanceDescriptors(*Analysis, *StateTree);
	const TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>* Descriptor = Descriptors.FindByPredicate([InstanceId](const TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>& Candidate)
		{
			return Candidate->Id == InstanceId;
		});
	if (Descriptor == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The analysed trace has no instance with ID %lld that runs State Tree '%s'; list them with GetDebuggerInstances."),
			InstanceID, *StateTree->GetName()));
		return {};
	}

	// As a Rewind Debugger track, read this instance's events from the start of the trace; the time stays where it was.
	Analysis->EventCollection = UE::StateTreeDebugger::FInstanceEventCollection(InstanceId);
	Analysis->ScrubState = UE::StateTreeDebugger::FScrubState(&Analysis->EventCollection);
	Analysis->LastTraceReadTime = 0.;
	Analysis->InstanceStateTree.Reset((*Descriptor)->StateTree.Get());
	Analysis->InstanceLinkedStateTrees = (*Descriptor)->LinkedStateTrees;
	UE::StateTree::Editor::Private::SyncDebuggerAnalysis(*Analysis);
	Analysis->ScrubState.SetScrubTime(Analysis->ScrubTime, /*bForceRefresh*/true);
	return UE::StateTree::Editor::Private::MakeDebuggerFrame(*Analysis);
#else
	UE::StateTree::Editor::Private::RaiseDebuggerUnavailable();
	return {};
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

FStateTreeDebuggerFrame UStateTreeEditingSubsystem::SetDebuggerTime(UStateTree* StateTree, const double Time)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	FStateTreeScriptDebuggerAnalysis* Analysis = FindDebuggerAnalysis(StateTree);
	if (Analysis == nullptr)
	{
		return {};
	}
	if (!FMath::IsFinite(Time) || Time < 0.)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass a time of 0 seconds or more; got %f."), Time));
		return {};
	}
	Analysis->ScrubTime = Time;
	UE::StateTree::Editor::Private::SyncDebuggerAnalysis(*Analysis);
	Analysis->ScrubState.SetScrubTime(Time, /*bForceRefresh*/true);
	return UE::StateTree::Editor::Private::MakeDebuggerFrame(*Analysis);
#else
	UE::StateTree::Editor::Private::RaiseDebuggerUnavailable();
	return {};
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

FStateTreeDebuggerFrame UStateTreeEditingSubsystem::StepDebugger(UStateTree* StateTree, const EStateTreeDebuggerStep Step)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	FStateTreeScriptDebuggerAnalysis* Analysis = FindDebuggerAnalysis(StateTree);
	if (Analysis == nullptr)
	{
		return {};
	}
	if (Analysis->EventCollection.IsInvalid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No instance is selected in the trace analysis of State Tree '%s'; select one with SelectDebuggerInstance."), *StateTree->GetName()));
		return {};
	}
	UE::StateTree::Editor::Private::SyncDebuggerAnalysis(*Analysis);

	UE::StateTreeDebugger::FScrubState& ScrubState = Analysis->ScrubState;
	bool bCanStep = false;
	const TCHAR* Missing = TEXT("");
	switch (Step)
	{
	case EStateTreeDebuggerStep::NextStateChange:
		bCanStep = ScrubState.HasNextActiveStates();
		Missing = TEXT("later frame where the active states change");
		break;
	case EStateTreeDebuggerStep::PreviousStateChange:
		bCanStep = ScrubState.HasPreviousActiveStates();
		Missing = TEXT("earlier frame where the active states change");
		break;
	case EStateTreeDebuggerStep::NextFrameWithEvents:
		bCanStep = ScrubState.HasNextFrame();
		Missing = TEXT("later frame with events");
		break;
	case EStateTreeDebuggerStep::PreviousFrameWithEvents:
		bCanStep = ScrubState.HasPreviousFrame();
		Missing = TEXT("earlier frame with events");
		break;
	}
	if (!bCanStep)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The selected instance has no %s."), Missing));
		return {};
	}

	switch (Step)
	{
	case EStateTreeDebuggerStep::NextStateChange:
		Analysis->ScrubTime = ScrubState.GotoNextActiveStates();
		break;
	case EStateTreeDebuggerStep::PreviousStateChange:
		Analysis->ScrubTime = ScrubState.GotoPreviousActiveStates();
		break;
	case EStateTreeDebuggerStep::NextFrameWithEvents:
		Analysis->ScrubTime = ScrubState.GotoNextFrame();
		break;
	case EStateTreeDebuggerStep::PreviousFrameWithEvents:
		Analysis->ScrubTime = ScrubState.GotoPreviousFrame();
		break;
	}
	return UE::StateTree::Editor::Private::MakeDebuggerFrame(*Analysis);
#else
	UE::StateTree::Editor::Private::RaiseDebuggerUnavailable();
	return {};
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

FStateTreeDebuggerFrame UStateTreeEditingSubsystem::GetDebuggerFrame(UStateTree* StateTree)
{
#if WITH_STATETREE_TRACE_DEBUGGER
	FStateTreeScriptDebuggerAnalysis* Analysis = FindDebuggerAnalysis(StateTree);
	if (Analysis == nullptr)
	{
		return {};
	}
	UE::StateTree::Editor::Private::SyncDebuggerAnalysis(*Analysis);
	return UE::StateTree::Editor::Private::MakeDebuggerFrame(*Analysis);
#else
	UE::StateTree::Editor::Private::RaiseDebuggerUnavailable();
	return {};
#endif // WITH_STATETREE_TRACE_DEBUGGER
}

namespace UE::StateTree::Editor::Private
{
	/** @return whether States is a non-empty list of states of StateTree; raises otherwise. */
	bool AreStatesInTree(UStateTree* StateTree, const TArray<UStateTreeState*>& States)
	{
		if (StateTree == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
			return false;
		}
		if (States.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Pass at least one state."));
			return false;
		}

		const UStateTreeEditorData* EditorData = UStateTreeEditingSubsystem::GetEditorData(StateTree);
		for (const UStateTreeState* State : States)
		{
			if (State == nullptr || EditorData->GetStateByID(State->ID) != State)
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State '%s' is not in State Tree '%s'."), *GetNameSafe(State), *StateTree->GetName()));
				return false;
			}
		}
		return true;
	}

	/** Pastes in an undo transaction that also records the editor data, since the paste adds the copied bindings to it. */
	TArray<UStateTreeState*> PasteStatesUndoable(const FText& TransactionName, FStateTreeViewModel& ViewModel, UStateTreeEditorData& EditorData,
		const FString& Text, UStateTreeState* ParentState, const int32 Index)
	{
		TArray<UStateTreeState*> Pasted;
		{
			const FScopedTransaction Transaction(TransactionName);
			EditorData.Modify();
			Pasted = ViewModel.PasteStatesAsChildrenFromText(Text, ParentState, Index);
		}
		if (Pasted.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The text holds no State Tree states to paste; copy them with CopyStates or Copy in the State Tree view."));
		}
		return Pasted;
	}
}

TArray<UStateTreeState*> UStateTreeEditingSubsystem::DuplicateStates(UStateTree* StateTree, const TArray<UStateTreeState*>& States)
{
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return {};
	}

	// The view model validates the tree the first time it is made, which can repair parents or replace the editor data,
	// so the states and their placement are checked after it.
	TSharedRef<FStateTreeViewModel> ViewModel = FindOrAddViewModel(StateTree);
	if (!UE::StateTree::Editor::Private::AreStatesInTree(StateTree, States))
	{
		return {};
	}

	// The copies go after the first state that is not inside another of the states, as Duplicate places them.
	TSet<const UStateTreeState*> StateSet;
	for (const UStateTreeState* State : States)
	{
		StateSet.Add(State);
	}
	const UStateTreeState* AfterState = nullptr;
	for (const UStateTreeState* State : States)
	{
		const UStateTreeState* Ancestor = State->Parent;
		while (Ancestor != nullptr && !StateSet.Contains(Ancestor))
		{
			Ancestor = Ancestor->Parent;
		}
		if (Ancestor == nullptr)
		{
			AfterState = State;
			break;
		}
	}
	check(AfterState);

	UStateTreeEditorData* EditorData = GetEditorData(StateTree);
	UStateTreeState* ParentState = AfterState->Parent;
	const TArray<TObjectPtr<UStateTreeState>>& Siblings = ParentState ? ParentState->Children : EditorData->SubTrees;
	const int32 AfterIndex = Siblings.IndexOfByKey(AfterState);
	if (AfterIndex == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State '%s' is not among its parent's children in State Tree '%s'."), *AfterState->Name.ToString(), *StateTree->GetName()));
		return {};
	}

	const FString Text = FStateTreeViewModel::ExportStatesToText(EditorData, States);
	return UE::StateTree::Editor::Private::PasteStatesUndoable(NSLOCTEXT("StateTreeEditor", "DuplicateStates", "Duplicate State(s)"), *ViewModel, *EditorData, Text, ParentState, AfterIndex + 1);
}

FString UStateTreeEditingSubsystem::CopyStates(UStateTree* StateTree, const TArray<UStateTreeState*>& States)
{
	if (!UE::StateTree::Editor::Private::AreStatesInTree(StateTree, States))
	{
		return FString();
	}
	return FStateTreeViewModel::ExportStatesToText(GetEditorData(StateTree), States);
}

TArray<UStateTreeState*> UStateTreeEditingSubsystem::PasteStates(UStateTree* StateTree, const FString& Text, UStateTreeState* ParentState, int32 Index)
{
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return {};
	}
	if (!FStateTreeViewModel::CanPasteStatesFromText(Text))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The text holds no State Tree states to paste; copy them with CopyStates or Copy in the State Tree view."));
		return {};
	}

	// The view model validates the tree the first time it is made, which can replace the editor data, so the parent is checked after it.
	TSharedRef<FStateTreeViewModel> ViewModel = FindOrAddViewModel(StateTree);
	if (ParentState != nullptr && !UE::StateTree::Editor::Private::AreStatesInTree(StateTree, { ParentState }))
	{
		return {};
	}

	UStateTreeEditorData* EditorData = GetEditorData(StateTree);
	const TArray<TObjectPtr<UStateTreeState>>& Siblings = ParentState ? ParentState->Children : EditorData->SubTrees;
	if (Index < -1 || Index > Siblings.Num())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Index %d is out of range: %s has %d %s; pass 0 to %d, or -1 to append."), Index,
			ParentState ? *FString::Printf(TEXT("State '%s'"), *ParentState->Name.ToString()) : *FString::Printf(TEXT("State Tree '%s'"), *StateTree->GetName()),
			Siblings.Num(), ParentState ? TEXT("children") : TEXT("subtrees"), Siblings.Num()));
		return {};
	}

	return UE::StateTree::Editor::Private::PasteStatesUndoable(NSLOCTEXT("StateTreeEditor", "PasteStates", "Paste State(s)"), *ViewModel, *EditorData, Text, ParentState, Index == -1 ? Siblings.Num() : Index);
}

namespace UE::StateTree::Editor::Private
{
	/** Walks a State Tree's editor data as the Find window does, also descending into nodes' data, and collects matching properties. */
	struct FStateTreeFinder
	{
		FString Text;
		TArray<FStateTreeFindResult> Results;
		TArray<const UStateTree*> TreesToSearch;
		TSet<const UObject*> VisitedObjects;
		const UStateTree* StateTree = nullptr;
		FGuid StateID;
		FGuid NodeID;
		/** Whether State Trees the searched tree refers to, such as linked assets, are searched too. */
		bool bFollowReferencedTrees = true;
		/** Called for every editor node found; with an empty Text, nothing is matched and only this runs. */
		TFunction<void(const FStateTreeEditorNode&)> OnEditorNode;

		void Search(const UStateTree& InStateTree)
		{
			TreesToSearch.Add(&InStateTree);
			for (int32 TreeIndex = 0; TreeIndex < TreesToSearch.Num(); ++TreeIndex)
			{
				StateTree = TreesToSearch[TreeIndex];
				StateID.Invalidate();
				NodeID.Invalidate();
				if (const UObject* EditorData = StateTree->EditorData.Get())
				{
					VisitedObjects.Add(EditorData);
					SearchStruct(EditorData->GetClass(), EditorData, FString(), 0);
				}
			}
		}

		void AddIfMatches(const FProperty* Property, const FString& Path, const FString& Value)
		{
			if (Text.IsEmpty())
			{
				return;
			}
			if (Value.Contains(Text) || (Property != nullptr && Property->GetDisplayNameText().ToString().Contains(Text)))
			{
				FStateTreeFindResult& Result = Results.AddDefaulted_GetRef();
				Result.StateTree = StateTree;
				Result.StateID = StateID;
				Result.NodeID = NodeID;
				Result.PropertyPath = Path;
				Result.Value = Value;
			}
		}

		void AddTypeIfMatches(const FString& Path, const UStruct& Type)
		{
			if (Text.IsEmpty())
			{
				return;
			}
			if (Type.GetName().Contains(Text) || Type.GetDisplayNameText().ToString().Contains(Text))
			{
				FStateTreeFindResult& Result = Results.AddDefaulted_GetRef();
				Result.StateTree = StateTree;
				Result.StateID = StateID;
				Result.NodeID = NodeID;
				Result.PropertyPath = Path;
				Result.Value = Type.GetPathName();
			}
		}

		void SearchEditorNode(const FStateTreeEditorNode& EditorNode, const FString& Path, const int32 Depth)
		{
			if (OnEditorNode)
			{
				OnEditorNode(EditorNode);
			}
			TGuardValue<FGuid> NodeGuard(NodeID, EditorNode.ID);
			if (const UScriptStruct* NodeType = EditorNode.GetNode().GetScriptStruct())
			{
				AddTypeIfMatches(Path + TEXT(".Node"), *NodeType);
			}
			// A Blueprint node's type is its instance object's class; a native node's instance object only holds its data.
			if (EditorNode.InstanceObject != nullptr && EditorNode.InstanceObject->IsA<UStateTreeNodeBlueprintBase>())
			{
				AddTypeIfMatches(Path + TEXT(".InstanceObject"), *EditorNode.InstanceObject->GetClass());
			}
			SearchStruct(FStateTreeEditorNode::StaticStruct(), &EditorNode, Path, Depth);
		}

		void SearchStruct(const UStruct* Struct, const void* Data, const FString& Path, const int32 Depth)
		{
			constexpr int32 MaxDepth = 256;
			if (Depth > MaxDepth)
			{
				return;
			}

			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				const FProperty* Property = *It;
				if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
				{
					continue;
				}

				const FString PropertyPath = Path.IsEmpty() ? Property->GetName() : Path + TEXT(".") + Property->GetName();
				for (int32 ArrayIndex = 0; ArrayIndex < Property->ArrayDim; ++ArrayIndex)
				{
					SearchValue(Property, Property->ContainerPtrToValuePtr<void>(Data, ArrayIndex),
						Property->ArrayDim > 1 ? FString::Printf(TEXT("%s[%d]"), *PropertyPath, ArrayIndex) : PropertyPath, Depth + 1);
				}
			}
		}

		void SearchValue(const FProperty* Property, const void* Value, const FString& Path, const int32 Depth)
		{
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				if (StructProperty->Struct == FInstancedStruct::StaticStruct())
				{
					// A binding holds its property function's editor node in an instanced struct.
					const FInstancedStruct& InstancedStruct = *static_cast<const FInstancedStruct*>(Value);
					if (const FStateTreeEditorNode* EditorNode = InstancedStruct.GetPtr<const FStateTreeEditorNode>())
					{
						SearchEditorNode(*EditorNode, Path, Depth);
					}
					else if (const UScriptStruct* Type = InstancedStruct.GetScriptStruct())
					{
						SearchStruct(Type, InstancedStruct.GetMemory(), Path, Depth);
					}
				}
				else if (StructProperty->Struct == FStateTreeEditorNode::StaticStruct())
				{
					SearchEditorNode(*static_cast<const FStateTreeEditorNode*>(Value), Path, Depth);
				}
				else
				{
					SearchStruct(StructProperty->Struct, Value, Path, Depth);
				}
				return;
			}

			if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
			{
				FScriptArrayHelper Array(ArrayProperty, Value);
				for (int32 Index = 0; Index < Array.Num(); ++Index)
				{
					SearchValue(ArrayProperty->Inner, Array.GetRawPtr(Index), FString::Printf(TEXT("%s[%d]"), *Path, Index), Depth + 1);
				}
				return;
			}

			if (Property->IsA<FMapProperty>() || Property->IsA<FSetProperty>() || Property->IsA<FOptionalProperty>())
			{
				return;
			}

			// A soft reference names its asset by path, loaded or not.
			if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(Property))
			{
				const FString SoftPath = SoftObjectProperty->GetPropertyValue(Value).ToString();
				if (!SoftPath.IsEmpty())
				{
					AddIfMatches(Property, Path, SoftPath);
				}
				return;
			}

			if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
			{
				SearchObject(ObjectProperty, ObjectProperty->GetObjectPropertyValue(Value), Path, Depth);
				return;
			}

			FString Exported;
			if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property); ByteProperty != nullptr && ByteProperty->Enum != nullptr)
			{
				Exported = ByteProperty->Enum->GetDisplayNameTextByValue(ByteProperty->GetSignedIntPropertyValue(Value)).ToString();
			}
			else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
			{
				Exported = EnumProperty->GetEnum()->GetDisplayNameTextByValue(EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value)).ToString();
			}
			else
			{
				Property->ExportTextItem_Direct(Exported, Value, nullptr, nullptr, PPF_DebugDump);
			}
			if (!Exported.IsEmpty())
			{
				AddIfMatches(Property, Path, Exported);
			}
		}

		void SearchObject(const FObjectPropertyBase* Property, const UObject* Object, const FString& Path, const int32 Depth)
		{
			if (Object == nullptr || Object->HasAnyFlags(RF_Transient))
			{
				return;
			}

			const bool bInstanced = Property->HasAnyPropertyFlags(CPF_InstancedReference)
				|| (Property->HasAllPropertyFlags(CPF_ExportObject) && Object->GetClass()->HasAllClassFlags(CLASS_EditInlineNew));
			if (!bInstanced)
			{
				// A state's Parent points back up the tree; listing it would match every child of a matching state.
				if (!Object->IsA<UStateTreeState>())
				{
					AddIfMatches(Property, Path, Object->GetName());
				}
				const UStateTree* LinkedTree = Cast<UStateTree>(Object);
				if (LinkedTree != nullptr && bFollowReferencedTrees)
				{
					TreesToSearch.AddUnique(LinkedTree);
				}
				return;
			}

			bool bAlreadyVisited = false;
			VisitedObjects.Add(Object, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				return;
			}

			if (const UStateTreeState* State = Cast<UStateTreeState>(Object))
			{
				TGuardValue<FGuid> StateGuard(StateID, State->ID);
				TGuardValue<FGuid> NodeGuard(NodeID, FGuid());
				SearchStruct(Object->GetClass(), Object, Path, Depth);
				return;
			}

			SearchStruct(Object->GetClass(), Object, Path, Depth);
		}
	};
}

TArray<FStateTreeFindResult> UStateTreeEditingSubsystem::FindInStateTree(UStateTree* StateTree, const FString& Text) const
{
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return {};
	}
	if (Text.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass the text to search for; got an empty string."));
		return {};
	}

	UE::StateTree::Editor::Private::FStateTreeFinder Finder;
	Finder.Text = Text;
	Finder.Search(*StateTree);
	return MoveTemp(Finder.Results);
}

TArray<FGuid> UStateTreeEditingSubsystem::FindNodesOfType(UStateTree* StateTree, const UStruct* NodeType) const
{
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return {};
	}

	const UScriptStruct* NodeStruct = Cast<UScriptStruct>(NodeType);
	const UClass* NodeClass = Cast<UClass>(NodeType);
	if ((NodeStruct == nullptr || !NodeStruct->IsChildOf(FStateTreeNodeBase::StaticStruct()))
		&& (NodeClass == nullptr || !NodeClass->IsChildOf(UStateTreeNodeBlueprintBase::StaticClass())))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not a State Tree node struct or Blueprint node class."), *GetPathNameSafe(NodeType)));
		return {};
	}

	// The search walk reaches every editor node, including property functions in bindings, in one pass.
	TArray<FGuid> NodeIDs;
	UE::StateTree::Editor::Private::FStateTreeFinder Finder;
	Finder.bFollowReferencedTrees = false;
	Finder.OnEditorNode = [NodeStruct, NodeClass, &NodeIDs](const FStateTreeEditorNode& Node)
		{
			const UScriptStruct* Type = Node.GetNode().GetScriptStruct();
			const bool bMatches = NodeStruct != nullptr
				? Type != nullptr && Type->IsChildOf(NodeStruct)
				: Node.InstanceObject != nullptr && Node.InstanceObject->IsA(NodeClass);
			if (bMatches)
			{
				NodeIDs.AddUnique(Node.ID);
			}
		};
	Finder.Search(*StateTree);
	return NodeIDs;
}

namespace UE::StateTree::Editor::Private
{
	/** The State Tree reference and instance data an object holds, found by type among its properties, as a State Tree component holds them. */
	struct FOwnedStateTreeInstance
	{
		const FStateTreeReference* Reference = nullptr;
		FStateTreeInstanceData* InstanceData = nullptr;
	};

	bool FindOwnedStateTreeInstance(UObject* StateTreeOwner, FOwnedStateTreeInstance& OutInstance)
	{
		if (StateTreeOwner == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Pass the object that runs the State Tree, such as a State Tree component; got None."));
			return false;
		}

		int32 ReferenceCount = 0;
		int32 InstanceDataCount = 0;
		for (TFieldIterator<FStructProperty> It(StateTreeOwner->GetClass()); It; ++It)
		{
			if (It->Struct == FStateTreeReference::StaticStruct())
			{
				OutInstance.Reference = It->ContainerPtrToValuePtr<FStateTreeReference>(StateTreeOwner);
				++ReferenceCount;
			}
			else if (It->Struct == FStateTreeInstanceData::StaticStruct())
			{
				OutInstance.InstanceData = It->ContainerPtrToValuePtr<FStateTreeInstanceData>(StateTreeOwner);
				++InstanceDataCount;
			}
		}

		if (ReferenceCount != 1 || InstanceDataCount != 1)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' must hold one State Tree reference and one State Tree instance data to run a State Tree; it holds %d and %d."),
				*StateTreeOwner->GetName(), ReferenceCount, InstanceDataCount));
			return false;
		}
		return true;
	}

	/** @return the reference's parameter, looked up in a copy of the reference whose parameters match its State Tree's. */
	const FPropertyBagPropertyDesc* FindReferenceParameter(FStateTreeReference& SyncedReference, const FName ParameterName)
	{
		const UStateTree* StateTree = SyncedReference.GetStateTree();
		if (StateTree == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The State Tree reference has no State Tree; set one before using its parameters."));
			return nullptr;
		}

		if (SyncedReference.RequiresParametersSync())
		{
			SyncedReference.SyncParameters();
		}

		const FPropertyBagPropertyDesc* Desc = SyncedReference.GetParameters().FindPropertyDescByName(ParameterName);
		if (Desc == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State Tree '%s' has no parameter '%s'."), *StateTree->GetName(), *ParameterName.ToString()));
		}
		return Desc;
	}

	/**
	 * Checks that the text is a number the property can hold: an optional sign, digits, and for a floating-point property one
	 * decimal point. An integer loses its leading zeros, which the importer of some integer types reads as octal.
	 * @return whether the text is such a number; OutText receives the text to import.
	 */
	bool NormalizeNumber(const FStringView Text, const FNumericProperty& Property, FString& OutText)
	{
		const bool bAllowFraction = Property.IsFloatingPoint();
		int32 Index = 0;
		bool bNegative = false;
		if (Index < Text.Len() && (Text[Index] == TEXT('-') || Text[Index] == TEXT('+')))
		{
			bNegative = Text[Index] == TEXT('-');
			++Index;
		}

		const int32 DigitsStart = Index;
		bool bHasDigit = false;
		bool bHasPoint = false;
		for (; Index < Text.Len(); ++Index)
		{
			if (FChar::IsDigit(Text[Index]))
			{
				bHasDigit = true;
			}
			else if (Text[Index] == TEXT('.') && bAllowFraction && !bHasPoint)
			{
				bHasPoint = true;
			}
			else
			{
				return false;
			}
		}
		if (!bHasDigit)
		{
			return false;
		}

		if (bAllowFraction)
		{
			OutText = FString(Text);
			const double Number = FCString::Atod(*OutText);
			return FMath::IsFinite(Number) && (!Property.IsA<FFloatProperty>() || FMath::Abs(Number) <= TNumericLimits<float>::Max());
		}

		FStringView Digits = Text.RightChop(DigitsStart);
		while (Digits.Len() > 1 && Digits[0] == TEXT('0'))
		{
			Digits.RightChopInline(1);
		}

		// Text longer than the largest uint64 cannot fit any integer type, and would wrap when parsed.
		constexpr FStringView MaxUnsigned = TEXTVIEW("18446744073709551615");
		if (Digits.Len() > MaxUnsigned.Len() || (Digits.Len() == MaxUnsigned.Len() && Digits.Compare(MaxUnsigned, ESearchCase::CaseSensitive) > 0))
		{
			return false;
		}

		// CanHoldValue converts through the property's type and back, which cannot catch a value whose bits survive the round
		// trip with a different meaning: -1 for a uint64, or a value above MAX_int64 for a signed type. Those are decided here.
		const FString DigitsText(Digits);
		const uint64 Magnitude = FCString::Strtoui64(*DigitsText, nullptr, 10);
		if (bNegative && Magnitude != 0)
		{
			OutText = TEXT("-") + DigitsText;
			return !Property.IsA<FUInt64Property>() && Magnitude <= static_cast<uint64>(MAX_int64) + 1 && Property.CanHoldValue(static_cast<int64>(0 - Magnitude));
		}

		OutText = DigitsText;
		if (Magnitude > static_cast<uint64>(MAX_int64))
		{
			return Property.IsA<FUInt64Property>();
		}
		return Property.CanHoldValue(static_cast<int64>(Magnitude));
	}
}

namespace UE::StateTree::Editor::Private
{
	TArray<FStateTreeActiveStateInfo> MakeActiveStateInfos(const TConstArrayView<UE::StateTree::ExecutionContext::FStateCompletionInfo> StateCompletions)
	{
		using namespace UE::StateTree::ExecutionContext;

		TArray<FStateTreeActiveStateInfo> Result;
		Result.Reserve(StateCompletions.Num());
		for (const FStateCompletionInfo& StateCompletion : StateCompletions)
		{
			const UStateTree* FrameStateTree = StateCompletion.StateTree.Get();
			if (FrameStateTree == nullptr)
			{
				continue;
			}

			FStateTreeActiveStateInfo& StateInfo = Result.AddDefaulted_GetRef();
			StateInfo.StateTree = FrameStateTree;
			StateInfo.bGlobalTasks = !StateCompletion.StateHandle.IsValid();
			StateInfo.CompletionStatus = CastToRunStatus(StateCompletion.CompletionStatus);
			if (!StateInfo.bGlobalTasks)
			{
				StateInfo.StateID = FrameStateTree->GetStateIdFromHandle(StateCompletion.StateHandle);
				if (const FCompactStateTreeState* State = FrameStateTree->GetStateFromHandle(StateCompletion.StateHandle))
				{
					StateInfo.StateName = State->Name;
				}
			}

			StateInfo.Tasks.Reserve(StateCompletion.Tasks.Num());
			for (const FTaskCompletionInfo& TaskCompletion : StateCompletion.Tasks)
			{
				FStateTreeActiveTaskInfo& TaskInfo = StateInfo.Tasks.AddDefaulted_GetRef();
				TaskInfo.ID = FrameStateTree->GetNodeIdFromIndex(FStateTreeIndex16(TaskCompletion.TaskNodeIndex));
				TaskInfo.Name = TaskCompletion.Name;
				TaskInfo.Status = CastToRunStatus(TaskCompletion.Status);
				TaskInfo.bEnabled = TaskCompletion.bTaskEnabled;
				TaskInfo.bConsideredForCompletion = TaskCompletion.bConsideredForCompletion;
			}
		}
		return Result;
	}
}

TArray<FStateTreeActiveStateInfo> UStateTreeEditingSubsystem::GetActiveStates(UObject* StateTreeOwner) const
{
	using namespace UE::StateTree::ExecutionContext;

	TArray<FStateTreeActiveStateInfo> Result;
	UE::StateTree::Editor::Private::FOwnedStateTreeInstance Instance;
	if (!UE::StateTree::Editor::Private::FindOwnedStateTreeInstance(StateTreeOwner, Instance))
	{
		return Result;
	}

	const UStateTree* StateTree = Instance.Reference->GetStateTree();
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' has no State Tree set."), *StateTreeOwner->GetName()));
		return Result;
	}
	if (!StateTree->IsReadyToRun())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State Tree '%s' of '%s' has not compiled successfully, so it cannot run; compile it first."),
			*StateTree->GetName(), *StateTreeOwner->GetName()));
		return Result;
	}

	// A State Tree component runs its tree with its actor as the context owner, and a Behavior Tree's Run State Tree task with the
	// actor of the Behavior Tree component that holds the task's instance. State Tree's runtime validation expects every context
	// on the instance data to name the same owner.
	const UActorComponent* Component = Cast<UActorComponent>(StateTreeOwner);
	AActor* OwningActor = Component != nullptr ? Component->GetOwner() : StateTreeOwner->GetTypedOuter<AActor>();
	UObject* ContextOwner = OwningActor != nullptr ? OwningActor : StateTreeOwner;

	const FStateTreeReadOnlyExecutionContext Context(ContextOwner, StateTree, *Instance.InstanceData);
	return UE::StateTree::Editor::Private::MakeActiveStateInfos(Context.GetCompletionStatus());
}

namespace UE::StateTree::Editor::Private
{
	/** Long enough for any tick of an editor simulation, which runs no task; reached only if the simulation thread is stuck. */
	constexpr double SimulationTimeoutSeconds = 10.;

	bool WaitForSimulation(const Simulation::FSimulationExecution& SimulationExecution, const UStateTree& StateTree)
	{
		if (!SimulationExecution.WaitUntilIdle(SimulationTimeoutSeconds))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The simulation of State Tree '%s' did not respond within %.0f seconds."),
				*StateTree.GetName(), SimulationTimeoutSeconds));
			return false;
		}
		return true;
	}

	FStateTreeSimulationState MakeSimulationState(const Simulation::FActiveStatesChangedArgs& Args)
	{
		FStateTreeSimulationState State;
		State.RunStatus = Args.RunStatus;
		State.ActiveStates = MakeActiveStateInfos(Args.CompletionStatus);
		State.bWaitingForCondition = Args.Action == Simulation::EActionStatus::Pending && Args.PendingNode.IsSet();
		if (State.bWaitingForCondition)
		{
			const Simulation::FActiveNode& PendingNode = Args.PendingNode.GetValue();
			State.PendingConditionStateTree = PendingNode.StateTree.Get();
			State.PendingConditionID = PendingNode.NodeID;
			State.PendingConditionName = FName(Simulation::GetNodeName(PendingNode).ToString());
		}
		return State;
	}

	bool IsWaitingForCondition(const Simulation::FActiveStatesChangedArgs& Args)
	{
		return Args.Action == Simulation::EActionStatus::Pending && Args.PendingNode.IsSet();
	}

	/** @return whether the simulation can take a tick, an event or a finished task: it is not waiting on a condition and the tree still runs. */
	bool CanSimulationGoOn(const Simulation::FActiveStatesChangedArgs& Args, const UStateTree& StateTree)
	{
		if (IsWaitingForCondition(Args))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The simulation of State Tree '%s' is waiting for condition '%s'; decide it with ResolveSimulationCondition first."),
				*StateTree.GetName(), *Simulation::GetNodeName(Args.PendingNode.GetValue()).ToString()));
			return false;
		}
		if (Args.RunStatus != EStateTreeRunStatus::Running)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The simulation of State Tree '%s' has finished with %s; stop it and start a new one."),
				*StateTree.GetName(), *StaticEnum<EStateTreeRunStatus>()->GetNameStringByValue(static_cast<int64>(Args.RunStatus))));
			return false;
		}
		return true;
	}
}

void UStateTreeEditingSubsystem::HandlePreValidate(TNotNull<UStateTree*> StateTree)
{
	// Validation precedes every compile, which rebuilds the compiled data a simulation runs against. A simulation waiting at a
	// condition is in the middle of a tick that holds references into that data, so it must end before the rebuild. Any tree may be
	// a linked asset of a simulated one, and the Simulation tab ends its simulation on any compile too.
	if (IsInGameThread())
	{
		Simulations.Reset();
	}
}

void UStateTreeEditingSubsystem::HandleBeginPIE(const bool bIsSimulating)
{
	// As on the Simulation tab.
	Simulations.Reset();
}

bool UStateTreeEditingSubsystem::IsSimulationOutdated(const UStateTree& StateTree) const
{
	// NeedsRecompile also compares the editor data's hash, catching edits that did not mark the tree modified.
	return StateTree.IsEditorDataDirty() || NeedsRecompile(&StateTree) || (GEditor != nullptr && GEditor->IsPlaySessionInProgress());
}

bool UStateTreeEditingSubsystem::TickSimulations(const float DeltaTime)
{
	// The dirty flag is cheap enough to check every frame; the hash is compared on each script call.
	for (auto It = Simulations.CreateIterator(); It; ++It)
	{
		const UStateTree* StateTree = It.Value()->StateTree.Get();
		if (StateTree == nullptr || StateTree->IsEditorDataDirty())
		{
			It.RemoveCurrent();
		}
	}
	return true;
}

UE::StateTree::Editor::Simulation::FSimulationExecution* UStateTreeEditingSubsystem::FindValidSimulation(UStateTree* StateTree)
{
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return nullptr;
	}

	const FObjectKey Key(StateTree);
	const TSharedPtr<FStateTreeScriptSimulation>* Found = Simulations.Find(Key);
	if (Found == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State Tree '%s' is not being simulated; start a simulation with StartSimulation."), *StateTree->GetName()));
		return nullptr;
	}

	// As on the Simulation tab, a change to the tree invalidates the simulation.
	if (!(*Found)->Execution->IsValid() || IsSimulationOutdated(*StateTree))
	{
		Simulations.Remove(Key);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The simulation of State Tree '%s' ended because the tree changed or a play session started; compile the tree and start a new simulation."),
			*StateTree->GetName()));
		return nullptr;
	}
	return (*Found)->Execution.Get();
}

FStateTreeSimulationState UStateTreeEditingSubsystem::StartSimulation(UStateTree* StateTree)
{
	using namespace UE::StateTree::Editor;

	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return {};
	}
#if WITH_STATETREE_DEBUG
	if (const TSharedPtr<FStateTreeScriptSimulation>* Existing = Simulations.Find(FObjectKey(StateTree)))
	{
		if ((*Existing)->Execution->IsValid() && !IsSimulationOutdated(*StateTree))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State Tree '%s' is already being simulated; stop it with StopSimulation first."), *StateTree->GetName()));
			return {};
		}
		Simulations.Remove(FObjectKey(StateTree));
	}
	if (GEditor != nullptr && GEditor->IsPlaySessionInProgress())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("A State Tree cannot be simulated while a play session runs."));
		return {};
	}
	// NeedsRecompile also compares the editor data's hash, catching edits that did not mark the tree modified.
	if (StateTree->IsEditorDataDirty() || !StateTree->IsReadyToRun() || NeedsRecompile(StateTree))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State Tree '%s' must be compiled with no changes since before it can be simulated; compile it first."), *StateTree->GetName()));
		return {};
	}

	if (!PreValidateHandle.IsValid())
	{
		PreValidateHandle = FStateTreeEditorModule::GetModule().OnPreValidateStateTree().AddUObject(this, &UStateTreeEditingSubsystem::HandlePreValidate);
	}
	if (!BeginPIEHandle.IsValid())
	{
		BeginPIEHandle = UE::Editor::PIE::OnBegin.AddUObject(this, &UStateTreeEditingSubsystem::HandleBeginPIE);
	}
	if (!SimulationTickerHandle.IsValid())
	{
		SimulationTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UStateTreeEditingSubsystem::TickSimulations));
	}

	const TSharedRef<FStateTreeScriptSimulation> ScriptSimulation = MakeShared<FStateTreeScriptSimulation>();
	ScriptSimulation->StateTree.Reset(StateTree);
	ScriptSimulation->Execution = MakeShared<Simulation::FSimulationExecution>(StateTree);
	Simulation::FSimulationExecution& SimulationExecution = *ScriptSimulation->Execution;
	if (!SimulationExecution.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("State Tree '%s' could not be simulated."), *StateTree->GetName()));
		return {};
	}
	SimulationExecution.Start();
	Simulations.Add(FObjectKey(StateTree), ScriptSimulation);
	if (!Private::WaitForSimulation(SimulationExecution, *StateTree))
	{
		return {};
	}
	return Private::MakeSimulationState(SimulationExecution.GetCurrentState());
#else
	UKismetSystemLibrary::RaiseScriptError(TEXT("This build cannot simulate State Trees."));
	return {};
#endif // WITH_STATETREE_DEBUG
}

FStateTreeSimulationState UStateTreeEditingSubsystem::TickSimulation(UStateTree* StateTree, const float DeltaTime)
{
	using namespace UE::StateTree::Editor;

	Simulation::FSimulationExecution* SimulationExecution = FindValidSimulation(StateTree);
	if (SimulationExecution == nullptr || !Private::WaitForSimulation(*SimulationExecution, *StateTree))
	{
		return {};
	}
	if (!FMath::IsFinite(DeltaTime) || DeltaTime < 0.f)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass a delta time of 0 seconds or more; got %f."), DeltaTime));
		return {};
	}
	if (!Private::CanSimulationGoOn(SimulationExecution->GetCurrentState(), *StateTree))
	{
		return {};
	}

	SimulationExecution->Tick(DeltaTime);
	if (!Private::WaitForSimulation(*SimulationExecution, *StateTree))
	{
		return {};
	}
	return Private::MakeSimulationState(SimulationExecution->GetCurrentState());
}

FStateTreeSimulationState UStateTreeEditingSubsystem::ResolveSimulationCondition(UStateTree* StateTree, const bool bPasses)
{
	using namespace UE::StateTree::Editor;

	Simulation::FSimulationExecution* SimulationExecution = FindValidSimulation(StateTree);
	if (SimulationExecution == nullptr || !Private::WaitForSimulation(*SimulationExecution, *StateTree))
	{
		return {};
	}
	const Simulation::FActiveStatesChangedArgs Args = SimulationExecution->GetCurrentState();
	if (!Private::IsWaitingForCondition(Args))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The simulation of State Tree '%s' is not waiting for a condition; a tick stops at each condition it tests."),
			*StateTree->GetName()));
		return {};
	}

	SimulationExecution->ResumeCondition(Args.PendingNode.GetValue(), bPasses);
	if (!Private::WaitForSimulation(*SimulationExecution, *StateTree))
	{
		return {};
	}
	return Private::MakeSimulationState(SimulationExecution->GetCurrentState());
}

void UStateTreeEditingSubsystem::FinishSimulationTask(UStateTree* StateTree, const FGuid TaskID, const bool bSucceeded)
{
	using namespace UE::StateTree::Editor;
	using namespace UE::StateTree::ExecutionContext;

	Simulation::FSimulationExecution* SimulationExecution = FindValidSimulation(StateTree);
	if (SimulationExecution == nullptr || !Private::WaitForSimulation(*SimulationExecution, *StateTree))
	{
		return;
	}
	const Simulation::FActiveStatesChangedArgs Args = SimulationExecution->GetCurrentState();
	if (!Private::CanSimulationGoOn(Args, *StateTree))
	{
		return;
	}

	// As on the Simulation tab, only the enabled tasks of the active states that count toward their state's completion can be finished.
	for (const FStateCompletionInfo& StateCompletion : Args.CompletionStatus)
	{
		const UStateTree* FrameStateTree = StateCompletion.StateTree.Get();
		if (FrameStateTree == nullptr)
		{
			continue;
		}
		for (const FTaskCompletionInfo& TaskCompletion : StateCompletion.Tasks)
		{
			const FStateTreeIndex16 TaskIndex(TaskCompletion.TaskNodeIndex);
			if (!TaskCompletion.bTaskEnabled || FrameStateTree->GetNodeIdFromIndex(TaskIndex) != TaskID)
			{
				continue;
			}
			if (!TaskCompletion.bConsideredForCompletion)
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Task '%s' of the simulation of State Tree '%s' does not count toward its state's completion, so it cannot be finished."),
					*TaskCompletion.Name.ToString(), *StateTree->GetName()));
				return;
			}
			if (TaskCompletion.Status != UE::StateTree::ETaskCompletionStatus::Running)
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Task '%s' of the simulation of State Tree '%s' has already finished."),
					*TaskCompletion.Name.ToString(), *StateTree->GetName()));
				return;
			}

			SimulationExecution->FinishTask(FrameStateTree, TaskIndex, bSucceeded ? EStateTreeFinishTaskType::Succeeded : EStateTreeFinishTaskType::Failed);
			Private::WaitForSimulation(*SimulationExecution, *StateTree);
			return;
		}
	}

	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not an enabled task of an active state in the simulation of State Tree '%s'."),
		*TaskID.ToString(EGuidFormats::DigitsWithHyphens), *StateTree->GetName()));
}

void UStateTreeEditingSubsystem::SendSimulationEvent(UStateTree* StateTree, const FGameplayTag Tag, const FInstancedStruct& Payload, const FName Origin)
{
	using namespace UE::StateTree::Editor;

	Simulation::FSimulationExecution* SimulationExecution = FindValidSimulation(StateTree);
	if (SimulationExecution == nullptr || !Private::WaitForSimulation(*SimulationExecution, *StateTree))
	{
		return;
	}
	// As the event queue, which takes an event with a tag, a payload or both.
	if (!Tag.IsValid() && !Payload.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass the event's tag or payload; got neither."));
		return;
	}
	if (!Private::CanSimulationGoOn(SimulationExecution->GetCurrentState(), *StateTree))
	{
		return;
	}

	SimulationExecution->SendEvent(Tag, FConstStructView(Payload.GetScriptStruct(), Payload.GetMemory()), Origin);
	Private::WaitForSimulation(*SimulationExecution, *StateTree);
}

void UStateTreeEditingSubsystem::StopSimulation(UStateTree* StateTree)
{
	using namespace UE::StateTree::Editor;

	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return;
	}
	const FObjectKey Key(StateTree);
	const TSharedPtr<FStateTreeScriptSimulation>* Found = Simulations.Find(Key);
	if (Found == nullptr)
	{
		return;
	}

	// As the tab's Stop, the tree exits its active states. A simulation waiting at a condition only takes a ResumeCondition, so it
	// ends as Terminate does: destroying it ends its thread.
	Simulation::FSimulationExecution& SimulationExecution = *(*Found)->Execution;
	if (SimulationExecution.IsValid()
		&& SimulationExecution.WaitUntilIdle(Private::SimulationTimeoutSeconds)
		&& SimulationExecution.GetLastReportedState().Action == Simulation::EActionStatus::Completed)
	{
		SimulationExecution.Stop();
		SimulationExecution.WaitUntilIdle(Private::SimulationTimeoutSeconds);
	}
	Simulations.Remove(Key);
}

bool UStateTreeEditingSubsystem::IsSimulating(UStateTree* StateTree)
{
	if (StateTree == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass a State Tree; got None."));
		return false;
	}
	const TSharedPtr<FStateTreeScriptSimulation>* Found = Simulations.Find(FObjectKey(StateTree));
	if (Found == nullptr)
	{
		return false;
	}
	if (!(*Found)->Execution->IsValid() || IsSimulationOutdated(*StateTree))
	{
		Simulations.Remove(FObjectKey(StateTree));
		return false;
	}
	return true;
}

FStateTreeSimulationState UStateTreeEditingSubsystem::GetSimulationState(UStateTree* StateTree)
{
	using namespace UE::StateTree::Editor;

	Simulation::FSimulationExecution* SimulationExecution = FindValidSimulation(StateTree);
	if (SimulationExecution == nullptr || !Private::WaitForSimulation(*SimulationExecution, *StateTree))
	{
		return {};
	}
	return Private::MakeSimulationState(SimulationExecution->GetCurrentState());
}

FStateTreeReference UStateTreeEditingSubsystem::SyncStateTreeReferenceParameters(const FStateTreeReference& Reference) const
{
	FStateTreeReference Result = Reference;
	if (Result.RequiresParametersSync())
	{
		Result.SyncParameters();
	}
	return Result;
}

FString UStateTreeEditingSubsystem::GetStateTreeReferenceParameterValue(const FStateTreeReference& Reference, FName ParameterName) const
{
	FStateTreeReference Synced = Reference;
	const FPropertyBagPropertyDesc* Desc = UE::StateTree::Editor::Private::FindReferenceParameter(Synced, ParameterName);
	if (Desc == nullptr)
	{
		return FString();
	}

	TValueOrError<FString, EPropertyBagResult> Value = Synced.GetParameters().GetValueSerializedString(ParameterName);
	return Value.HasValue() ? Value.StealValue() : FString();
}

FStateTreeReference UStateTreeEditingSubsystem::SetStateTreeReferenceParameterValue(const FStateTreeReference& Reference, FName ParameterName, const FString& Value) const
{
	FStateTreeReference Result = Reference;
	const FPropertyBagPropertyDesc* Desc = UE::StateTree::Editor::Private::FindReferenceParameter(Result, ParameterName);
	if (Desc == nullptr)
	{
		return Reference;
	}

	// The importer reads some malformed text without failing: a lone sign, "1.2.3" or an out-of-range integer as a number, an
	// object path that does not resolve as None. Numbers are checked before importing and an object path must resolve, so a typo
	// is reported to the caller. Text left after the value is refused, and the importer's error message, when it writes one,
	// explains the refusal.
	const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Desc->CachedProperty);
	if (NumericProperty != nullptr && NumericProperty->IsEnum())
	{
		NumericProperty = nullptr;
	}
	const FString TrimmedValue = Value.TrimStartAndEnd();
	FString ImportValue = Value;
	const bool bValidNumber = NumericProperty == nullptr || UE::StateTree::Editor::Private::NormalizeNumber(TrimmedValue, *NumericProperty, ImportValue);

	FStringOutputDevice ImportErrors;
	void* ValueAddress = Desc->CachedProperty->ContainerPtrToValuePtr<void>(Result.GetMutableParameters().GetMutableValue().GetMemory());
	const TCHAR* ImportEnd = nullptr;
	if (bValidNumber)
	{
		ImportEnd = Desc->CachedProperty->ImportText_Direct(*ImportValue, ValueAddress, nullptr, PPF_None, &ImportErrors);
	}
	if (ImportEnd != nullptr)
	{
		while (FChar::IsWhitespace(*ImportEnd))
		{
			++ImportEnd;
		}
	}
	if (ImportEnd == nullptr || *ImportEnd != TEXT('\0'))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Cannot set parameter '%s' of State Tree '%s' to '%s': the text is not a valid %s value.%s%s"),
			*ParameterName.ToString(), *GetNameSafe(Result.GetStateTree()), *Value, *Desc->CachedProperty->GetCPPType(),
			ImportErrors.IsEmpty() ? TEXT("") : TEXT(" "), *ImportErrors.TrimStartAndEnd()));
		return Reference;
	}

	if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Desc->CachedProperty))
	{
		if (ObjectProperty->GetObjectPropertyValue(ValueAddress) == nullptr && !TrimmedValue.Equals(TEXT("None"), ESearchCase::IgnoreCase))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Cannot set parameter '%s' of State Tree '%s' to '%s': no %s is found at that path; pass None to clear it."),
				*ParameterName.ToString(), *GetNameSafe(Result.GetStateTree()), *Value, *GetNameSafe(ObjectProperty->PropertyClass)));
			return Reference;
		}
	}

	Result.SetPropertyOverridden(Desc->ID, true);
	return Result;
}

FStateTreeReference UStateTreeEditingSubsystem::ClearStateTreeReferenceParameterOverride(const FStateTreeReference& Reference, FName ParameterName) const
{
	FStateTreeReference Result = Reference;
	const FPropertyBagPropertyDesc* Desc = UE::StateTree::Editor::Private::FindReferenceParameter(Result, ParameterName);
	if (Desc == nullptr)
	{
		return Reference;
	}

	Result.SetPropertyOverridden(Desc->ID, false);
	return Result;
}

TArray<FName> UStateTreeEditingSubsystem::GetStateTreeReferenceOverriddenParameterNames(const FStateTreeReference& Reference) const
{
	TArray<FName> Result;
	const FStateTreeReference Synced = SyncStateTreeReferenceParameters(Reference);
	if (const UPropertyBag* Bag = Synced.GetParameters().GetPropertyBagStruct())
	{
		for (const FPropertyBagPropertyDesc& Desc : Bag->GetPropertyDescs())
		{
			if (Synced.IsPropertyOverridden(Desc.ID))
			{
				Result.Add(Desc.Name);
			}
		}
	}
	return Result;
}
