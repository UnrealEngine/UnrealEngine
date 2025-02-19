// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextStateTree_EditorData.h"

#include "AnimGraphUncookedOnlyUtils.h"
#include "AnimNextStateTree.h"
#include "AnimNextStateTreeEditorOnlyTypes.h"
#include "AnimNextStateTreeWorkspaceAssetUserData.h"
#include "Conditions/AnimNextStateTreeRigVMConditionBase.h"
#include "DataInterface/AnimNextDataInterface_EditorData.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "Entries/AnimNextVariableEntry.h"
#include "Entries/AnimNextAnimationGraphEntry.h"
#include "Graph/AnimNextAnimationGraphSchema.h"
#include "Graph/RigUnit_AnimNextGraphRoot.h"
#include "Graph/RigDecorator_AnimNextCppTrait.h"
#include "Graph/RigUnit_AnimNextTraitStack.h"
#include "RigVMCompiler/RigVMCompiler.h"
#include "RigVMModel/RigVMClient.h"
#include "RigVMModel/RigVMGraph.h"
#include "TraitCore/TraitRegistry.h"
#include "TraitCore/Trait.h"
#include "AnimStateTreeTrait.h"
#include "Entries/AnimNextDataInterfaceEntry.h"
#include "Traits/BlendStackTrait.h"
#include "Traits/BlendSmoother.h"

TSubclassOf<UAssetUserData> UAnimNextStateTree_EditorData::GetAssetUserDataClass() const
{
	return UAnimNextStateTreeWorkspaceAssetUserData::StaticClass();
}

void UAnimNextStateTree_EditorData::RecompileVM()
{
	UAnimNextAnimationGraph_EditorData::RecompileVM();

	UAnimNextStateTree* AnimationStateTree = UE::AnimNext::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this);

	UStateTree* InnerStateTree = AnimationStateTree->StateTree;

	UStateTreeEditorData* InnerEditorData = Cast<UStateTreeEditorData>(InnerStateTree->EditorData);
	InnerEditorData->RootParameters.ResetParametersAndOverrides();
	InnerEditorData->RootParameters.Parameters = AnimationStateTree->VariableDefaults;
}

TConstArrayView<TSubclassOf<UAnimNextRigVMAssetEntry>> UAnimNextStateTree_EditorData::GetEntryClasses() const
{
	static const TSubclassOf<UAnimNextRigVMAssetEntry> Classes[] =
{
		UAnimNextVariableEntry::StaticClass(),
		UAnimNextAnimationGraphEntry::StaticClass(),
		UAnimNextDataInterfaceEntry::StaticClass(),
	};

	return Classes;
}

void UAnimNextStateTree_EditorData::OnPreCompileGetProgrammaticVariables(const FRigVMCompileSettings& InSettings, TArray<FAnimNextProgrammaticVariable>& OutVariables)
{
	if (UAnimNextStateTree* AnimStateTree = UE::AnimNext::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this))
	{
		// Give child nodes a chance to add compile-time only variables
		FAnimNextStateTreeProgrammaticVariableParams ProgrammaticVariableParams(this, InSettings, RigVMClient, OutVariables);

		// Populate UID info on our nodes
		auto MakeNodeVariables = [&](UStateTreeState& State, UStateTreeState* ParentState)
		{
			for (const FStateTreeEditorNode& Node : State.EnterConditions)
			{
				// Manually check for each child node type, UStruct's do not reflect interfaces so we can't use an interface here.
				if (const FAnimNextStateTreeRigVMConditionBase* Condition = Node.Node.GetPtr<FAnimNextStateTreeRigVMConditionBase>())
				{
					FStateTreeBindableStructDesc Desc;
					Desc.StatePath = State.GetPath() + TEXT("/EnterConditions");
					Desc.Struct = Condition->GetInstanceDataType();
					Desc.Name = Node.GetName();
					Desc.ID = Node.ID;
					Desc.DataSource = EStateTreeBindableStructSource::Condition;

					// Graph gen isn't const since we need to cache generated names in the node
					const_cast<FAnimNextStateTreeRigVMConditionBase*>(Condition)->GetProgrammaticVariables(ProgrammaticVariableParams, &State, Desc);
				}
			}

			// @TODO: Add RigVM graph task support
			//for (const FStateTreeEditorNode& Node : State.Tasks)
			//{
			//}

			return EStateTreeVisitor::Continue;
		};

		if (AnimStateTree->StateTree)
		{
			if (UStateTreeEditorData* StateTreeEditorData = Cast<UStateTreeEditorData>(AnimStateTree->StateTree->EditorData))
			{
				StateTreeEditorData->VisitHierarchy(MakeNodeVariables);
			}
		}
	}
}

void UAnimNextStateTree_EditorData::OnPreCompileGetProgrammaticGraphs(const FRigVMCompileSettings& InSettings, TArray<URigVMGraph*>& OutGraphs)
{
	if (UAnimNextStateTree* AnimStateTree = UE::AnimNext::UncookedOnly::FUtils::GetAsset<UAnimNextStateTree>(this))
	{
		URigVMGraph* Graph = NewObject<URigVMGraph>(this, NAME_None, RF_Transient);
		Graph->SetSchemaClass(UAnimNextAnimationGraphSchema::StaticClass());

		UAnimNextController* Controller = CastChecked<UAnimNextController>(RigVMClient.GetOrCreateController(Graph));
		UE::AnimNext::UncookedOnly::FAnimGraphUtils::SetupAnimGraph(FRigUnit_AnimNextGraphRoot::DefaultEntryPoint, Controller, false);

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

		const FName BlendStackTraitName = Controller->AddTraitByName(TraitStackNode->GetFName(), *UE::AnimNext::FTraitRegistry::Get().Find(UE::AnimNext::FBlendStackCoreTrait::TraitUID)->GetTraitName(), INDEX_NONE, TEXT(""), false);
		
		if (BlendStackTraitName == NAME_None)
		{
			InSettings.ReportError(TEXT("Failed to add BlendStack trait to node"));
			return;
		}
		
		const FName StateTreeTraitName = Controller->AddTraitByName(TraitStackNode->GetFName(), *UE::AnimNext::FTraitRegistry::Get().Find(UE::AnimNext::FStateTreeTrait::TraitUID)->GetTraitName(), INDEX_NONE, TEXT(""), false);

		if (StateTreeTraitName == NAME_None)
		{
			InSettings.ReportError(TEXT("Failed to add StateTree trait to node"));
			return;
		}

		const FName SmootherTraitName = Controller->AddTraitByName(TraitStackNode->GetFName(), *UE::AnimNext::FTraitRegistry::Get().Find(UE::AnimNext::FBlendSmootherCoreTrait::TraitUID)->GetTraitName(), INDEX_NONE, TEXT(""), false);

		if (SmootherTraitName == NAME_None)
		{
			InSettings.ReportError(TEXT("Failed to add Blend Smoother Core trait to node"));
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

		// Give child nodes a chance to add graphs
		FAnimNextStateTreeProgrammaticGraphParams ProgrammaticGraphParams(this, InSettings, RigVMClient, OutGraphs);

		// Populate UID info on our nodes
		auto MakeNodeGraphs = [&](UStateTreeState& State, UStateTreeState* ParentState)
		{
			for (const FStateTreeEditorNode& Node : State.EnterConditions)
			{
				// Manually check for each child node type, UStruct's do not reflect interfaces so we can't use an interface here.
				if (const FAnimNextStateTreeRigVMConditionBase* Condition = Node.Node.GetPtr<FAnimNextStateTreeRigVMConditionBase>())
				{
					FStateTreeBindableStructDesc Desc;
					Desc.StatePath = State.GetPath() + TEXT("/EnterConditions");
					Desc.Struct = Condition->GetInstanceDataType();
					Desc.Name = Node.GetName();
					Desc.ID = Node.ID;
					Desc.DataSource = EStateTreeBindableStructSource::Condition;

					// Graph gen isn't const since we need to cache generated names in the node
					const_cast<FAnimNextStateTreeRigVMConditionBase*>(Condition)->GetProgrammaticGraphs(ProgrammaticGraphParams, &State, Desc);
				}
			}

			// @TODO: Add RigVM graph task support
			//for (const FStateTreeEditorNode& Node : State.Tasks)
			//{
			//}

			return EStateTreeVisitor::Continue;
		};

		if (AnimStateTree->StateTree)
		{
			if (UStateTreeEditorData* StateTreeEditorData = Cast<UStateTreeEditorData>(AnimStateTree->StateTree->EditorData))
			{
				StateTreeEditorData->VisitHierarchy(MakeNodeGraphs);
			}
		}

		// @TODO: This has to be the last graph or ST will not execute. Figure out why, graph order should not be implicitly required
		OutGraphs.Add(Graph);
	}
}
