// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNextStateTree_EditorData.h"

#include "AnimGraphUncookedOnlyUtils.h"
#include "AnimNextExports.h"
#include "UAFCompilationScope.h"
#include "AnimNextStateTree.h"
#include "AnimNextStateTreeEditorData.h"
#include "AnimNextStateTreeEditorOnlyTypes.h"
#include "AnimNextStateTreeWorkspaceAssetUserData.h"
#include "Conditions/AnimNextStateTreeRigVMConditionBase.h"
#include "BindingPropertyUtils.h"
#include "BindableValue/UAFBindableTypes.h"
#include "Compilation/AnimNextGetGraphCompileContext.h"
#include "Variables/AnimNextSharedVariables_EditorData.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "StateTree.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"
#include "AnimNode/UAFConditions/UAFStateAnimTaskIsValidCondition.h"
#include "Entries/AnimNextVariableEntry.h"
#include "Entries/AnimNextAnimationGraphEntry.h"
#include "Graph/AnimNextAnimationGraphSchema.h"
#include "Graph/RigUnit_AnimNextGraphRoot.h"
#include "Graph/RigDecorator_AnimNextCppTrait.h"
#include "Graph/RigUnit_AnimNextTraitStack.h"
#include "RigVMCompiler/RigVMCompiler.h"
#include "RigVMModel/RigVMClient.h"
#include "RigVMModel/RigVMGraph.h"
#include "Tasks/AnimNextStateTreeRigVMTaskBase.h"
#include "Tasks/UAFStateTreeSetVariableTask.h"
#include "BindableValue/UAFOutputPropertyBinding.h"
#include "TraitCore/TraitRegistry.h"
#include "TraitCore/Trait.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"
#include "UAFNavigationToken.h"
#include "UAFStateTreeNavigationRequest.h"
#include "PropertyBindingPath.h"
#include "StructUtils/InstancedStruct.h"
#include "AnimStateTreeTrait.h"
#include "Entries/AnimNextSharedVariablesEntry.h"
#include "Traits/BlendStackTrait.h"
#include "Traits/BlendSmoother.h"
#include "Traits/BlendSmootherPerBoneTraitData.h"

TSubclassOf<UAssetUserData> UAnimNextStateTree_EditorData::GetAssetUserDataClass() const
{
	return UAnimNextStateTreeWorkspaceAssetUserData::StaticClass();
}

void UAnimNextStateTree_EditorData::RecompileVM()
{
	UUAFAnimGraph_EditorData::RecompileVM();

	// Skip further state tree compilation if we had errors in regular asset compilation. It can create spurious errors
	if (bErrorsDuringCompilation)
	{
		return;
	}

	UAnimNextStateTree* AnimationStateTree = UE::UAF::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this);
	UE::UAF::UncookedOnly::FCompilationScope CompileScope(AnimationStateTree);

	FCompilerResultsLog& CompileLog = UE::UAF::UncookedOnly::FCompilationScope::GetLogForObject(AnimationStateTree);

	// We can't safely recompile the StateTree while a PIE session is running, as live instances may be executing it.
	// The RigVM asset itself was already recompiled by the base RecompileVM() call above; only skip the StateTree pass.
	if (GEditor && GEditor->IsPlaySessionInProgress())
	{
		CompileLog.Note(*FString::Printf(TEXT("StateTree '%s' compilation was skipped because PIE was running"), *AnimationStateTree->GetName()));
		return;
	}

	UStateTree* InnerStateTree = AnimationStateTree->StateTree;

	// Recompile ST as we just updated our variables propertybag. It may have changed from an external shared variables update.
	FStateTreeCompilerLog Log;
	UStateTreeEditingSubsystem::CompileStateTree(InnerStateTree, Log);

	TArray<TSharedRef<FTokenizedMessage>> Messages = Log.ToTokenizedMessages();
	for (const TSharedRef<FTokenizedMessage>& Message : Messages)
	{
		CompileLog.AddTokenizedMessage(Message);
	}
}

TConstArrayView<TSubclassOf<UUAFRigVMAssetEntry>> UAnimNextStateTree_EditorData::GetEntryClasses() const
{
	static const TSubclassOf<UUAFRigVMAssetEntry> Classes[] =
{
		UAnimNextVariableEntry::StaticClass(),
		UAnimNextAnimationGraphEntry::StaticClass(),
		UUAFSharedVariablesEntry::StaticClass(),
	};

	return Classes;
}

TConstArrayView<EUAFVariableScope> UAnimNextStateTree_EditorData::GetAllowedVariableScopes() const
{
	// Derived asset types opt in to Parameter with their own override.
	if (GetClass() == UAnimNextStateTree_EditorData::StaticClass())
	{
		static const EUAFVariableScope StateTreeScopes[] = { EUAFVariableScope::Internal, EUAFVariableScope::Parameter, EUAFVariableScope::Local };
		return StateTreeScopes;
	}
	return Super::GetAllowedVariableScopes();
}

void UAnimNextStateTree_EditorData::OnPreCompileAsset(FRigVMCompileSettings& InSettings)
{
	Super::OnPreCompileAsset(InSettings);

	UAnimNextStateTree* AnimStateTree = UE::UAF::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this);
	if (AnimStateTree == nullptr || AnimStateTree->StateTree == nullptr)
	{
		return;
	}

	UStateTreeEditorData* StateTreeEditorData = Cast<UStateTreeEditorData>(AnimStateTree->StateTree->EditorData);
	if (StateTreeEditorData == nullptr)
	{
		return;
	}

	FCompilerResultsLog& Log = UE::UAF::UncookedOnly::FCompilationScope::GetLogForObject(AnimStateTree);

	// Pick up Parameter variables added, removed or retyped on the assets that the anim nodes play.
	// The walk doesn't follow object references, so the editor data covers the global tasks and evaluators, and each state covers its own nodes.
	auto RefreshOwnerParameterBindings = [&Log](UObject& InOwner)
	{
		TArray<FName> DroppedBindings;
		UE::UAF::RefreshParameterBindingsIn(InOwner, &DroppedBindings);

		for (const FName DroppedBinding : DroppedBindings)
		{
			const FText Message = FText::Format(NSLOCTEXT("AnimNextStateTree_EditorData", "DroppedParameterBinding", "@@ lost its binding for parameter '{0}', because the parameter changed on the asset its anim node plays."), FText::FromName(DroppedBinding));
			Log.Warning(*Message.ToString(), &InOwner);
		}
	};
	RefreshOwnerParameterBindings(*StateTreeEditorData);

	// InOwner is the state or editor data that holds InNode.
	auto PreCompileTask = [](FStateTreeEditorNode& InNode, UObject& InOwner)
	{
		if (FAnimNextStateTreeRigVMTaskBase* Task = InNode.Node.GetMutablePtr<FAnimNextStateTreeRigVMTaskBase>())
		{
			Task->OnPreCompileAsset(InNode.GetInstance());
		}
		else
		{
			UpdateSetVariableTask(InNode, &InOwner);
		}
	};

	// Refresh any cached property bag on Call-Function nodes whose function signature has changed since the node was last edited.
	StateTreeEditorData->VisitHierarchy([&RefreshOwnerParameterBindings, &PreCompileTask, &Log](UStateTreeState& State, UStateTreeState* /*ParentState*/)
	{
		RefreshOwnerParameterBindings(State);

		// UAF State Anim Task Is Valid primes the state's anim nodes, so the other enter conditions run before it
		for (int32 Index = 0; Index < State.EnterConditions.Num() - 1; ++Index)
		{
			if (State.EnterConditions[Index].Node.GetPtr<UE::UAF::StateTree::FUAFStateAnimTaskIsValidCondition>() != nullptr)
			{
				Log.Warning(*NSLOCTEXT("AnimNextStateTree_EditorData", "IsValidNotLast", "@@ must have 'UAF State Anim Task Is Valid' as its last enter condition.").ToString(), &State);
				break;
			}
		}

		for (FStateTreeEditorNode& Node : State.EnterConditions)
		{
			if (FAnimNextStateTreeRigVMConditionBase* Condition = Node.Node.GetMutablePtr<FAnimNextStateTreeRigVMConditionBase>())
			{
				Condition->OnPreCompileAsset(Node.GetInstance());
			}
		}
		for (FStateTreeTransition& Transition : State.Transitions)
		{
			for (FStateTreeEditorNode& Node : Transition.Conditions)
			{
				if (FAnimNextStateTreeRigVMConditionBase* Condition = Node.Node.GetMutablePtr<FAnimNextStateTreeRigVMConditionBase>())
				{
					Condition->OnPreCompileAsset(Node.GetInstance());
				}
			}
		}
		for (FStateTreeEditorNode& Node : State.Tasks)
		{
			PreCompileTask(Node, State);
		}
		return EStateTreeVisitor::Continue;
	});
	for (FStateTreeEditorNode& Node : StateTreeEditorData->GlobalTasks)
	{
		PreCompileTask(Node, *StateTreeEditorData);
	}
}

void UAnimNextStateTree_EditorData::UpdateSetVariableTask(FStateTreeEditorNode& InNode, UObject* InOwnerToModify)
{
	// The variable's name or type may have changed since the task was set up.
	// Take the type from the editor data, because this asset's own variables aren't compiled yet.
	if (InNode.Node.GetPtr<FUAFStateTreeSetVariableTask>() != nullptr)
	{
		FUAFStateTreeSetVariableTaskInstanceData* InstanceData = InNode.GetInstance().GetMutablePtr<FUAFStateTreeSetVariableTaskInstanceData>();
		// A value that isn't set up is left to the task's compile to report, so the task doesn't silently write a default nobody chose.
		if (InstanceData != nullptr && InstanceData->GetValueDesc() != nullptr)
		{
			const FAnimNextParamType VariableType = UE::UAF::UncookedOnly::FUtils::FindVariableType(InstanceData->Variable);
			// Only a native struct's variables carry editor metadata.
			const UScriptStruct* ProviderStruct = Cast<UScriptStruct>(InstanceData->Variable.GetObject());
			const FProperty* MetaDataSource = ProviderStruct ? ProviderStruct->FindPropertyByName(InstanceData->Variable.GetName()) : nullptr;
			// The compile can run inside the edit that made the value stale, so the owner joins that edit's transaction.
			FUAFStateTreeSetVariableTask::UpdateValueToVariable(*InstanceData, VariableType, FUAFStateTreeSetVariableTask::EValueUpdate::ConvertValue, MetaDataSource, InOwnerToModify);
		}
	}
}

UStateTreeEditorData* UAnimNextStateTree_EditorData::GetStateTreeEditorData() const
{
	const UAnimNextStateTree* AnimStateTree = UE::UAF::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this);
	return AnimStateTree != nullptr && AnimStateTree->StateTree != nullptr ? Cast<UStateTreeEditorData>(AnimStateTree->StateTree->EditorData) : nullptr;
}

#define LOCTEXT_NAMESPACE "AnimNextStateTree_EditorData"

namespace UE::UAF::StateTree::EditorDataPrivate
{
	// Calls InVisitor with each state's enter conditions, transition conditions and tasks, then with each global task.
	// InOwner is the state or editor data that holds the node, and InState is null for a global task.
	// InVisitor returns true to stop the walk.
	// Returns true if InVisitor stopped the walk.
	static bool ForEachEditorNode(UStateTreeEditorData& InEditorData, TFunctionRef<bool(FStateTreeEditorNode& InNode, UObject& InOwner, UStateTreeState* InState)> InVisitor)
	{
		bool bStopped = false;
		auto VisitNodes = [&InVisitor, &bStopped](TArray<FStateTreeEditorNode>& InNodes, UObject& InOwner, UStateTreeState* InState)
		{
			for (FStateTreeEditorNode& Node : InNodes)
			{
				if (bStopped)
				{
					return;
				}
				bStopped = InVisitor(Node, InOwner, InState);
			}
		};

		InEditorData.VisitHierarchy([&VisitNodes, &bStopped](UStateTreeState& State, UStateTreeState* /*ParentState*/)
		{
			VisitNodes(State.EnterConditions, State, &State);
			for (FStateTreeTransition& Transition : State.Transitions)
			{
				VisitNodes(Transition.Conditions, State, &State);
			}
			VisitNodes(State.Tasks, State, &State);
			return bStopped ? EStateTreeVisitor::Break : EStateTreeVisitor::Continue;
		});
		VisitNodes(InEditorData.GlobalTasks, InEditorData, nullptr);
		return bStopped;
	}

	// Readies InOwner, the state or editor data holding a node, for an edit made because a variable changed.
	// Without undo, PrepareOwnerForEdit still marks InOwner's package dirty, so the edit is saved.
	static void PrepareOwnerForEdit(UObject& InOwner, bool bSetupUndoRedo)
	{
		if (bSetupUndoRedo)
		{
			InOwner.Modify();
		}
		else
		{
			InOwner.MarkPackageDirty();
		}
	}

	// Finds the node of InEditorData that holds InTarget at InPropertyPath, then applies InMutate to InTarget.
	// The binding walk reports the asset as the owner of every node's bindable, so only the bindable's address identifies the node.
	template<typename TBindable>
	static bool MutateNodeBindableAtSite(UStateTreeEditorData& InEditorData, const TBindable* InTarget, const FString& InPropertyPath, TBindable* (*InResolve)(void*, const UStruct*, const FString&),
		TFunctionRef<void(TBindable*)> InMutate, bool bSetupUndoRedo)
	{
		if (InTarget == nullptr)
		{
			return false;
		}

		return ForEachEditorNode(InEditorData, [InTarget, &InPropertyPath, InResolve, &InMutate, bSetupUndoRedo](FStateTreeEditorNode& InNode, UObject& InOwner, UStateTreeState* /*InState*/)
		{
			TBindable* Bindable = InNode.Node.IsValid() ? InResolve(InNode.Node.GetMutableMemory(), InNode.Node.GetScriptStruct(), InPropertyPath) : nullptr;
			if (Bindable == nullptr || Bindable != InTarget)
			{
				return false;
			}
			PrepareOwnerForEdit(InOwner, bSetupUndoRedo);
			InMutate(Bindable);
			return true;
		});
	}
}

void UAnimNextStateTree_EditorData::ForEachBindingProperty(const UStruct* InMatchType, UE::UAF::UncookedOnly::FBindableVisitor InVisitor) const
{
	Super::ForEachBindingProperty(InMatchType, InVisitor);

	UStateTreeEditorData* StateTreeEditorData = GetStateTreeEditorData();
	if (StateTreeEditorData == nullptr)
	{
		return;
	}

	// Walk each state-tree node struct (condition/tasks)
	const UAnimNextStateTree* AnimStateTree = UE::UAF::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this);
	UE::UAF::StateTree::EditorDataPrivate::ForEachEditorNode(*StateTreeEditorData, [InMatchType, &InVisitor, AnimStateTree](FStateTreeEditorNode& Node, UObject& /*Owner*/, UStateTreeState* State)
	{
		const FGuid NodeID = Node.GetNodeID();
		UE::UAF::UncookedOnly::BindingPropertyUtils::Visit(Node.Node, InMatchType, [&InVisitor, State, NodeID](const void* NodeMemory, const UE::UAF::UncookedOnly::FUAFBindingSite& Site)
		{
			// Attaches a State Tree navigation request, so a compile message opens the node's state.
			// A global task has no state to open, so its messages link to the asset's details instead.
			UE::UAF::UncookedOnly::FUAFBindingSite NavigableSite = Site;
			if (State != nullptr)
			{
				NavigableSite.BuildNavigationRequest = [State, NodeID, PropertyPath = Site.PropertyPath]() -> TInstancedStruct<FWorkspaceNavigationRequest>
				{
					FPropertyBindingPath BindingPath(NodeID);
					BindingPath.FromString(PropertyPath);

					FUAFStateTreeNavigationRequest Request;
					Request.BindingPath = BindingPath;
					Request.NavigationObject = State;
					return TInstancedStruct<FUAFStateTreeNavigationRequest>::Make(Request);
				};
			}

			InVisitor(NodeMemory, NavigableSite);
		}, AnimStateTree);
		return false;
	});
}

void UAnimNextStateTree_EditorData::ForEachOtherVariableReference(UE::UAF::UncookedOnly::FVariableReferenceVisitor InVisitor) const
{
	using namespace UE::UAF::UncookedOnly;

	Super::ForEachOtherVariableReference(InVisitor);

	UStateTreeEditorData* StateTreeEditorData = GetStateTreeEditorData();
	if (StateTreeEditorData == nullptr)
	{
		return;
	}

	// Reports the variable a Set Variable task writes, which isn't a binding.
	// InState is null for a global task.
	// VisitSetVariableTask also reports a task that never runs, so the task follows a rename, but the compile skips the task.
	const UAnimNextStateTree* AnimStateTree = FUtils::GetAsset<UAnimNextStateTree>(this);
	auto VisitSetVariableTask = [&InVisitor, AnimStateTree](const FStateTreeEditorNode& InNode, UStateTreeState* InState, bool bInStateRuns)
	{
		// The State Tree compile reports a task with no variable.
		const FUAFStateTreeSetVariableTask* Task = InNode.Node.GetPtr<FUAFStateTreeSetVariableTask>();
		const FUAFStateTreeSetVariableTaskInstanceData* InstanceData = Task != nullptr ? InNode.Instance.GetPtr<FUAFStateTreeSetVariableTaskInstanceData>() : nullptr;
		if (InstanceData == nullptr || InstanceData->Variable.IsNone())
		{
			return;
		}

		const FName VariableMember = GET_MEMBER_NAME_CHECKED(FUAFStateTreeSetVariableTaskInstanceData, Variable);
		const FPropertyBagPropertyDesc* ValueDesc = InstanceData->GetValueDesc();

		FUAFVariableReferenceSite Site;
		Site.Reference = InstanceData->Variable;
		Site.OwningObject = AnimStateTree;
		Site.ReferencePath = FString::Printf(TEXT("%s.%s"), InState != nullptr ? *InState->Name.ToString() : TEXT("GlobalTasks"), *VariableMember.ToString());
		Site.Flags = EAnimNextExportedVariableFlags::Write;
		Site.NodeID = InNode.ID;
		Site.ValueType = ValueDesc != nullptr ? FAnimNextParamType::FromPropertyBagPropertyDesc(*ValueDesc) : FAnimNextParamType();
		Site.bCheckOnCompile = Task->bTaskEnabled && bInStateRuns;
		if (InState != nullptr)
		{
			Site.Description = FText::Format(LOCTEXT("SetVariableTaskDescription", "Set Variable in state '{0}'"), FText::FromName(InState->Name));
			Site.BuildNavigationRequest = [InState, InstanceID = InNode.ID, VariableMember]() -> TInstancedStruct<FWorkspaceNavigationRequest>
			{
				FUAFStateTreeNavigationRequest Request;
				Request.BindingPath = FPropertyBindingPath(InstanceID, VariableMember);
				Request.NavigationObject = InState;
				return TInstancedStruct<FUAFStateTreeNavigationRequest>::Make(Request);
			};
		}
		else
		{
			// A global task has no state to open, so its messages link to the asset's details instead.
			Site.Description = LOCTEXT("GlobalSetVariableTaskDescription", "Global Set Variable task");
		}
		InVisitor(Site);
	};

	// A disabled state never runs, and neither do the states under it, because selection stops at the disabled state.
	// A Subtree state is a root of its own, so Linked states enter it past a disabled parent.
	// The visit reaches a parent before its children.
	TSet<const UStateTreeState*> SkippedStates;
	StateTreeEditorData->VisitHierarchy([&VisitSetVariableTask, &SkippedStates](UStateTreeState& State, UStateTreeState* ParentState)
	{
		const bool bStateRuns = State.bEnabled && (State.Type == EStateTreeStateType::Subtree || !SkippedStates.Contains(ParentState));
		if (!bStateRuns)
		{
			SkippedStates.Add(&State);
		}
		for (const FStateTreeEditorNode& Node : State.Tasks)
		{
			VisitSetVariableTask(Node, &State, bStateRuns);
		}
		return EStateTreeVisitor::Continue;
	});
	for (const FStateTreeEditorNode& Node : StateTreeEditorData->GlobalTasks)
	{
		VisitSetVariableTask(Node, nullptr, true);
	}
}

bool UAnimNextStateTree_EditorData::SetVariableReferenceAtSite(const UE::UAF::UncookedOnly::FUAFVariableReferenceSite& InSite, const FAnimNextVariableReference& InNewRef, bool bSetupUndoRedo)
{
	if (Super::SetVariableReferenceAtSite(InSite, InNewRef, bSetupUndoRedo))
	{
		return true;
	}

	// Only a Set Variable task's site names a node without naming a bindable.
	UStateTreeEditorData* StateTreeEditorData = GetStateTreeEditorData();
	if (StateTreeEditorData == nullptr || !InSite.NodeID.IsValid() || InSite.OwningBindable != nullptr || InSite.OwningOutput != nullptr)
	{
		return false;
	}

	return UE::UAF::StateTree::EditorDataPrivate::ForEachEditorNode(*StateTreeEditorData, [&InSite, &InNewRef, bSetupUndoRedo](FStateTreeEditorNode& InNode, UObject& InOwner, UStateTreeState* /*InState*/)
	{
		const bool bIsSetVariableTask = InNode.ID == InSite.NodeID && InNode.Node.GetPtr<FUAFStateTreeSetVariableTask>() != nullptr;
		FUAFStateTreeSetVariableTaskInstanceData* InstanceData = bIsSetVariableTask ? InNode.Instance.GetMutablePtr<FUAFStateTreeSetVariableTaskInstanceData>() : nullptr;
		if (InstanceData == nullptr)
		{
			return false;
		}

		UE::UAF::StateTree::EditorDataPrivate::PrepareOwnerForEdit(InOwner, bSetupUndoRedo);
		InstanceData->Variable = InNewRef;
		// The task's value follows the variable's new name and type, and keeps its data.
		// UpdateSetVariableTask leaves the value alone when the variable is cleared.
		UpdateSetVariableTask(InNode, nullptr);
		return true;
	});
}

bool UAnimNextStateTree_EditorData::MutateBindableAtSite(const UE::UAF::UncookedOnly::FUAFBindingSite& InSite, TFunctionRef<void(FBindableValueBase*)> InMutate, bool bSetupUndoRedo)
{
	// Base owns RigVM-pin (anim-graph) bindings; only non-base sites fall through to the state-node container.
	if (Super::MutateBindableAtSite(InSite, InMutate, bSetupUndoRedo))
	{
		return true;
	}

	UStateTreeEditorData* StateTreeEditorData = GetStateTreeEditorData();
	return StateTreeEditorData != nullptr && UE::UAF::StateTree::EditorDataPrivate::MutateNodeBindableAtSite<FBindableValueBase>(*StateTreeEditorData, InSite.GetOwningBindable(), InSite.PropertyPath,
		&UE::UAF::UncookedOnly::BindingPropertyUtils::ResolvePathToBindable, InMutate, bSetupUndoRedo);
}

bool UAnimNextStateTree_EditorData::MutateOutputBindableAtSite(const UE::UAF::UncookedOnly::FUAFBindingSite& InSite, TFunctionRef<void(FBindableOutputBase*)> InMutate, bool bSetupUndoRedo)
{
	// Base owns RigVM-pin (anim-graph) bindings; only non-base sites fall through to the state-node container.
	if (Super::MutateOutputBindableAtSite(InSite, InMutate, bSetupUndoRedo))
	{
		return true;
	}

	UStateTreeEditorData* StateTreeEditorData = GetStateTreeEditorData();
	return StateTreeEditorData != nullptr && UE::UAF::StateTree::EditorDataPrivate::MutateNodeBindableAtSite<FBindableOutputBase>(*StateTreeEditorData, InSite.OwningOutput, InSite.PropertyPath,
		&UE::UAF::UncookedOnly::BindingPropertyUtils::ResolvePathToOutputBindable, InMutate, bSetupUndoRedo);
}

#undef LOCTEXT_NAMESPACE

void UAnimNextStateTree_EditorData::OnPreCompileGetProgrammaticGraphs(const FRigVMCompileSettings& InSettings, FAnimNextGetGraphCompileContext& OutCompileContext)
{
	Super::OnPreCompileGetProgrammaticGraphs(InSettings, OutCompileContext);

	if (UAnimNextStateTree* AnimStateTree = UE::UAF::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this))
	{
		URigVMGraph* Graph = NewObject<URigVMGraph>(this, NAME_None, RF_Transient);
		Graph->SetSchemaClass(UAnimNextAnimationGraphSchema::StaticClass());

		UAnimNextController* Controller = CastChecked<UAnimNextController>(RigVMClient.GetOrCreateController(Graph));
		UE::UAF::UncookedOnly::FAnimGraphUtils::SetupAnimGraph(FRigUnit_AnimNextGraphRoot::DefaultEntryPoint, Controller, false);

		if (Controller->GetGraph()->GetNodes().Num() != 1)
		{
			InSettings.ReportError(TEXT("Expected singular FRigUnit_AnimNextGraphRoot node"));
			return;
		}
		
		URigVMNode* EntryNode = Controller->GetGraph()->GetNodes()[0];			
		URigVMPin* BeginExecutePin = EntryNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_AnimNextGraphRoot, Result));

		if (BeginExecutePin == nullptr)
		{
			InSettings.ReportError(TEXT("Failed to retrieve Result pin from FRigUnit_AnimNextGraphRoot node"));
			return;
		}

		URigVMUnitNode* TraitStackNode = Controller->AddUnitNode(FRigUnit_AnimNextTraitStack::StaticStruct(), FRigVMStruct::ExecuteName, FVector2D(-800.0f, 0.0f), FString(), false);

		if (TraitStackNode == nullptr)
		{
			InSettings.ReportError(TEXT("Failed to spawn FRigUnit_AnimNextTraitStack node"));
			return;
		}

		const FName BlendStackTraitName = Controller->AddTraitByName(TraitStackNode->GetFName(), *UE::UAF::FTraitRegistry::Get().Find(UE::UAF::FBlendStackCoreTrait::TraitUID)->GetTraitName(), INDEX_NONE, TEXT(""), false);
		
		if (BlendStackTraitName == NAME_None)
		{
			InSettings.ReportError(TEXT("Failed to add BlendStack trait to node"));
			return;
		}
		
		const FName StateTreeTraitName = Controller->AddTraitByName(TraitStackNode->GetFName(), *UE::UAF::FTraitRegistry::Get().Find(UE::UAF::FStateTreeTrait::TraitUID)->GetTraitName(), INDEX_NONE, TEXT(""), false);

		if (StateTreeTraitName == NAME_None)
		{
			InSettings.ReportError(TEXT("Failed to add StateTree trait to node"));
			return;
		}

		const FName SmootherTraitName = Controller->AddTraitByName(TraitStackNode->GetFName(), *UE::UAF::FTraitRegistry::Get().Find(UE::UAF::FBlendSmootherCoreTrait::TraitUID)->GetTraitName(), INDEX_NONE, TEXT(""), false);

		if (SmootherTraitName == NAME_None)
		{
			InSettings.ReportError(TEXT("Failed to add Blend Smoother Core trait to node"));
			return;
		}
					
		const FName SmootherPerBoneTraitName = Controller->AddTraitStruct(TraitStackNode, TInstancedStruct<FAnimNextBlendSmootherPerBoneCoreTraitSharedData>::Make(), INDEX_NONE, false, false);

		if (SmootherPerBoneTraitName == NAME_None)
		{
			InSettings.ReportError(TEXT("Failed to add Blend Smoother Per Bone Core trait to node"));
			return;
		}

		URigVMPin* StateTreeReferencePin = TraitStackNode->FindTrait(StateTreeTraitName, GET_MEMBER_NAME_STRING_CHECKED(FAnimNextStateTreeTraitSharedData, StateTreeReference));
		if (StateTreeReferencePin == nullptr)
		{
			InSettings.ReportError(TEXT("Failed to retrieve StateTreeReference pin"));
			return;
		}
		
		FStateTreeReference Ref;
		Ref.SetStateTree(AnimStateTree->StateTree);

		FString PinValue;
		FStateTreeReference::StaticStruct()->ExportText(PinValue, &Ref, nullptr, nullptr, 0, nullptr);
		Controller->SetPinDefaultValue(StateTreeReferencePin->GetPinPath(), PinValue, true, false);
		
		URigVMPin* TraitResult = TraitStackNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_AnimNextTraitStack, Result));
		if (TraitResult == nullptr)
		{
			InSettings.ReportError(TEXT("Failed to retrieve Result pin"));
			return;
		}

		if (!Controller->AddLink(TraitResult, BeginExecutePin, false))
		{
			InSettings.ReportError(TEXT("Failed to link TraitStack and Graph Output pins"));
			return;
		}

		// @TODO: This has to be the last graph or ST will not execute. Figure out why, graph order should not be implicitly required
		OutCompileContext.GetMutableProgrammaticGraphs().Add(Graph);
	}
}

void UAnimNextStateTree_EditorData::OnPostCompileVariables(const FRigVMCompileSettings& InSettings, const FAnimNextGetVariableCompileContext& InCompileContext)
{
	Super::OnPostCompileVariables(InSettings, InCompileContext);

	CombinedVariablesPropertyBag = GenerateCombinedPropertyBag(InSettings, InCompileContext);
}
