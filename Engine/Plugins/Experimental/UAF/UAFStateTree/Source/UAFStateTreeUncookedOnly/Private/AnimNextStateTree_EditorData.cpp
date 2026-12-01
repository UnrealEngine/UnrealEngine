// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextStateTree_EditorData.h"

#include "AnimGraphUncookedOnlyUtils.h"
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

	// Refresh any cached property bag on Call-Function nodes whose function signature has changed since the node was last edited.
	StateTreeEditorData->VisitHierarchy([&RefreshOwnerParameterBindings](UStateTreeState& State, UStateTreeState* /*ParentState*/)
	{
		RefreshOwnerParameterBindings(State);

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
			if (FAnimNextStateTreeRigVMTaskBase* Task = Node.Node.GetMutablePtr<FAnimNextStateTreeRigVMTaskBase>())
			{
				Task->OnPreCompileAsset(Node.GetInstance());
			}
			else
			{
				UpdateSetVariableTask(Node, State);
			}
		}
		return EStateTreeVisitor::Continue;
	});
	for (FStateTreeEditorNode& Node : StateTreeEditorData->GlobalTasks)
	{
		UpdateSetVariableTask(Node, *StateTreeEditorData);
	}
}

void UAnimNextStateTree_EditorData::UpdateSetVariableTask(FStateTreeEditorNode& InNode, UObject& InOwner)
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
			FUAFStateTreeSetVariableTask::UpdateValueToVariable(*InstanceData, VariableType, FUAFStateTreeSetVariableTask::EValueUpdate::ConvertValue, MetaDataSource, &InOwner);
		}
	}
}

#define LOCTEXT_NAMESPACE "AnimNextStateTree_EditorData"

void UAnimNextStateTree_EditorData::ValidateOtherVariableReferences(const FAnimNextRigVMAssetCompileContext& InContext) const
{
	Super::ValidateOtherVariableReferences(InContext);

	UAnimNextStateTree* AnimStateTree = UE::UAF::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this);
	UStateTreeEditorData* StateTreeEditorData = AnimStateTree && AnimStateTree->StateTree ? Cast<UStateTreeEditorData>(AnimStateTree->StateTree->EditorData) : nullptr;
	if (StateTreeEditorData == nullptr)
	{
		return;
	}

	// A disabled state never runs, and neither do the states under it, because selection stops at the disabled state.
	// A Subtree state is a root of its own, so Linked states enter it past a disabled parent.
	// The visit reaches a parent before its children.
	TSet<const UStateTreeState*> SkippedStates;
	StateTreeEditorData->VisitHierarchy([this, &InContext, &SkippedStates, AnimStateTree](UStateTreeState& State, UStateTreeState* ParentState)
	{
		if (!State.bEnabled || (State.Type != EStateTreeStateType::Subtree && SkippedStates.Contains(ParentState)))
		{
			SkippedStates.Add(&State);
			return EStateTreeVisitor::Continue;
		}
		for (const FStateTreeEditorNode& Node : State.Tasks)
		{
			ValidateSetVariableTask(InContext, *AnimStateTree, Node, &State);
		}
		return EStateTreeVisitor::Continue;
	});
	for (const FStateTreeEditorNode& Node : StateTreeEditorData->GlobalTasks)
	{
		ValidateSetVariableTask(InContext, *AnimStateTree, Node, nullptr);
	}
}

void UAnimNextStateTree_EditorData::ValidateSetVariableTask(const FAnimNextRigVMAssetCompileContext& InContext, const UAnimNextStateTree& InAsset, const FStateTreeEditorNode& InNode, UStateTreeState* InState) const
{
	using namespace UE::UAF::UncookedOnly;

	// The State Tree compile rejects a task without a variable, and a disabled task never runs.
	const FUAFStateTreeSetVariableTask* Task = InNode.Node.GetPtr<FUAFStateTreeSetVariableTask>();
	const FUAFStateTreeSetVariableTaskInstanceData* InstanceData = Task != nullptr ? InNode.Instance.GetPtr<FUAFStateTreeSetVariableTaskInstanceData>() : nullptr;
	if (InstanceData == nullptr || InstanceData->Variable.IsNone() || !Task->bTaskEnabled)
	{
		return;
	}

	// The task writes its variable like a write binding does, so its target is checked the same way
	FUAFOutputPropertyBinding Target;
	Target.TargetType = EUAFBindingTargetType::Variable;
	Target.TargetVariable = InstanceData->Variable;
	const FPropertyBagPropertyDesc* ValueDesc = InstanceData->GetValueDesc();
	const FAnimNextParamType ValueType = ValueDesc != nullptr ? FAnimNextParamType::FromPropertyBagPropertyDesc(*ValueDesc) : FAnimNextParamType();
	const EBindingValidationResult Result = BindingPropertyUtils::Validation::ValidateOutputPropertyBinding(Target, ValueType, &InAsset);
	if (Result == EBindingValidationResult::Valid)
	{
		return;
	}

	const FName VariableMember = GET_MEMBER_NAME_CHECKED(FUAFStateTreeSetVariableTaskInstanceData, Variable);
	FUAFBindingSite Site;
	Site.OwningObject = &InAsset;
	Site.PropertyPath = VariableMember.ToString();
	// A global task has no state to open, so its message links to the asset's details instead
	if (InState != nullptr)
	{
		Site.BuildNavigationRequest = [InState, InstanceID = InNode.ID, VariableMember]() -> TInstancedStruct<FWorkspaceNavigationRequest>
		{
			FUAFStateTreeNavigationRequest Request;
			Request.BindingPath = FPropertyBindingPath(InstanceID, VariableMember);
			Request.NavigationObject = InState;
			return TInstancedStruct<FUAFStateTreeNavigationRequest>::Make(Request);
		};
	}

	const FText VariableText = FText::FromName(InstanceData->Variable.GetName());
	const FText ResultText = BindingPropertyUtils::Validation::ResultToText(Result);
	const FText MessageText = InState != nullptr
		? FText::Format(LOCTEXT("SetVariableTargetInvalid", "Set Variable in state '{0}' writing '{1}': {2}"), FText::FromName(InState->Name), VariableText, ResultText)
		: FText::Format(LOCTEXT("GlobalSetVariableTargetInvalid", "Global Set Variable task writing '{0}': {1}"), VariableText, ResultText);
	ReportBindingDiagnostic(InContext, Site, MessageText, BindingPropertyUtils::Validation::GetSeverity(Result));
}

#undef LOCTEXT_NAMESPACE

void UAnimNextStateTree_EditorData::ForEachBindingProperty(const UStruct* InMatchType, UE::UAF::UncookedOnly::FBindableVisitor InVisitor) const
{
	Super::ForEachBindingProperty(InMatchType, InVisitor);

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

	// Walk each state-tree node struct (condition/tasks)
	StateTreeEditorData->VisitHierarchy([InMatchType, &InVisitor, AnimStateTree](UStateTreeState& State, UStateTreeState* /*ParentState*/)
	{
		// Wrap the InVisitor to allow for 'attaching' correct navigation request type and data
		auto VisitNode = [InMatchType, &InVisitor, AnimStateTree, &State](FStateTreeEditorNode& Node)
		{
			const FGuid NodeID = Node.GetNodeID();
			UStateTreeState* StatePtr = &State;
			UE::UAF::UncookedOnly::BindingPropertyUtils::Visit(Node.Node, InMatchType, [&InVisitor, StatePtr, NodeID](const void* NodeMemory, const UE::UAF::UncookedOnly::FUAFBindingSite& Site)
			{
				UE::UAF::UncookedOnly::FUAFBindingSite NavigableSite = Site;

				NavigableSite.BuildNavigationRequest = [StatePtr, NodeID, PropertyPath = Site.PropertyPath]() -> TInstancedStruct<FWorkspaceNavigationRequest>
				{
					FPropertyBindingPath BindingPath(NodeID);
					BindingPath.FromString(PropertyPath);

					FUAFStateTreeNavigationRequest Request;
					Request.BindingPath = BindingPath;
					Request.NavigationObject = StatePtr;
					return TInstancedStruct<FUAFStateTreeNavigationRequest>::Make(Request);
				};

				InVisitor(NodeMemory, NavigableSite);
			}, AnimStateTree);
		};

		for (FStateTreeEditorNode& Node : State.EnterConditions)
		{
			VisitNode(Node);
		}
		for (FStateTreeTransition& Transition : State.Transitions)
		{
			for (FStateTreeEditorNode& Node : Transition.Conditions)
			{
				VisitNode(Node);
			}
		}
		for (FStateTreeEditorNode& Node : State.Tasks)
		{
			VisitNode(Node);
		}
		return EStateTreeVisitor::Continue;
	});
}

bool UAnimNextStateTree_EditorData::MutateBindableAtSite(const UE::UAF::UncookedOnly::FUAFBindingSite& InSite, TFunctionRef<void(FBindableValueBase*)> InMutate, bool bSetupUndoRedo)
{
	// Base owns RigVM-pin (anim-graph) bindings; only non-base sites fall through to the state-node container.
	if (Super::MutateBindableAtSite(InSite, InMutate, bSetupUndoRedo))
	{
		return true;
	}

	// Site's OwningObject in the case of StateTree is the asset itself, the references are held by BindableValue properties so compare the to-be-mutated site with the local bindable-value ptrs to (potentially) find the site which is due to be mutated
	const FBindableValueBase* TargetBindable = InSite.GetOwningBindable();
	if (TargetBindable == nullptr)
	{
		return false;
	}

	UAnimNextStateTree* AnimStateTree = UE::UAF::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this);
	UStateTreeEditorData* StateTreeEditorData = (AnimStateTree && AnimStateTree->StateTree) ? Cast<UStateTreeEditorData>(AnimStateTree->StateTree->EditorData) : nullptr;
	if (StateTreeEditorData == nullptr)
	{
		return false;
	}

	bool bHandled = false;
	auto MutateNode = [&InMutate, &InSite, TargetBindable, bSetupUndoRedo, &bHandled](FStateTreeEditorNode& Node, UStateTreeState& State)
	{
		FBindableValueBase* Bindable = UE::UAF::UncookedOnly::BindingPropertyUtils::ResolvePathToBindable(Node.Node.GetMutableMemory(), Node.Node.GetScriptStruct(), InSite.PropertyPath);
		if (Bindable == TargetBindable)
		{
			if (bSetupUndoRedo)
			{
				State.Modify();
			}
			InMutate(Bindable);
			bHandled = true;
		}
	};

	StateTreeEditorData->VisitHierarchy([&MutateNode, &bHandled](UStateTreeState& State, UStateTreeState* /*ParentState*/)
	{
		for (FStateTreeEditorNode& Node : State.EnterConditions)
		{
			MutateNode(Node, State);
		}
		for (FStateTreeTransition& Transition : State.Transitions)
		{
			for (FStateTreeEditorNode& Node : Transition.Conditions)
			{
				MutateNode(Node, State);
			}
		}
		for (FStateTreeEditorNode& Node : State.Tasks)
		{
			MutateNode(Node, State);
		}

		return bHandled ? EStateTreeVisitor::Break : EStateTreeVisitor::Continue;
	});

	return bHandled;
}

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
