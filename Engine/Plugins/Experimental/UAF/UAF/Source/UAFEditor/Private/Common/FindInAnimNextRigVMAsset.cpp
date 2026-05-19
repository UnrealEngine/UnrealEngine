// Copyright Epic Games, Inc. All Rights Reserved.

#include "FindInAnimNextRigVMAsset.h"
#include "IWorkspaceEditor.h"
#include "AnimNextEdGraphNode.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "EdGraph/RigVMEdGraph.h"
#include "EditorUtils.h"
#include "GraphEditor.h"
#include "IWorkspaceEditorModule.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateIconFinder.h"
#include "UncookedOnlyUtils.h"

#define LOCTEXT_NAMESPACE "FindInAnimNextRigVMAsset"

namespace UE::UAF::Editor
{

//////////////////////////////////////////////////////////////////////////
// FFindInAnimNextRigVMAssetResult

FFindInAnimNextRigVMAssetResult::FFindInAnimNextRigVMAssetResult(const FFindInGraphResult::FCreateParams& InCreateParams)
	: FFindInGraphResult(InCreateParams)
{
}

void FFindInAnimNextRigVMAssetResult::JumpToNode(TWeakPtr<FAssetEditorToolkit> AssetEditorToolkit, const UEdGraphNode* InNode) const
{
	if (!InNode)
	{
		return;
	}

	TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = StaticCastSharedPtr<UE::Workspace::IWorkspaceEditor>(AssetEditorToolkit.Pin());
	if (!WorkspaceEditor)
	{
		return;
	}

	auto TryJumpInOpenEditor = [InNode]() -> bool
	{
		if (TSharedPtr<SGraphEditor> GraphEditor = SGraphEditor::FindGraphEditorForGraph(InNode->GetGraph()))
		{
			GraphEditor->JumpToNode(InNode, false);
			return true;
		}
		return false;
	};

	// Avoid touching focus contexts owned by other modules when the graph is already up.
	if (TryJumpInOpenEditor())
	{
		return;
	}

	// Have the parent group open the right graph with full UAF context, then retry.
	if (TSharedPtr<FFindInGraphGroupResult> ParentGroup = GetFirstParentGroup())
	{
		ParentGroup->SelectGroup(AssetEditorToolkit);
		if (TryJumpInOpenEditor())
		{
			return;
		}
	}

	// Fallback: no group ancestor or the group didn't surface this graph, open it directly.
	WorkspaceEditor->OpenObjects({ const_cast<UEdGraph*>(InNode->GetGraph()) });
	TryJumpInOpenEditor();
}


//////////////////////////////////////////////////////////////////////////
// FFindInAnimNextRigVMAssetGroupResult

FFindInAnimNextRigVMAssetGroupResult::FFindInAnimNextRigVMAssetGroupResult(const FFindInGraphResult::FCreateParams& InBaseParams, const FFindInGraphGroupResult::FGroupCreateParams& InGroupParams)
	: FFindInGraphGroupResult(InBaseParams, InGroupParams)
{
}

void FFindInAnimNextRigVMAssetGroupResult::SelectGroup(TWeakPtr<FAssetEditorToolkit> AssetEditorToolkit)
{
	const UObject* Target = TargetObject.Get();
	if (!Target)
	{
		return;
	}

	if (TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = StaticCastSharedPtr<UE::Workspace::IWorkspaceEditor>(AssetEditorToolkit.Pin()))
	{
		// Function-graph row: route through the shared UAF open path so the tab keeps full outliner context.
		if (const URigVMFunctionReferenceNode* FunctionReferenceNode = Cast<URigVMFunctionReferenceNode>(Target))
		{
			if (FunctionReferenceNode->IsReferencedNodeLoaded())
			{
				if (URigVMLibraryNode* FunctionDefinition = FunctionReferenceNode->LoadReferencedNode())
				{
					if (FUtils::OpenFunctionInWorkspace(WorkspaceEditor.ToSharedRef(), FunctionDefinition))
					{
						return;
					}
				}
			}
		}

		// @TODO: Make `OpenObjects` const, requires some wide but reasonable workspace refactors
		WorkspaceEditor->OpenObjects({ const_cast<UObject*>(Target) });
		return;
	}

	// Toolkit isn't a workspace editor, fall through to the engine-wide AssetEditorSubsystem path.
	FFindInGraphGroupResult::SelectGroup(AssetEditorToolkit);
}


//////////////////////////////////////////////////////////////////////////
// SFindInAnimNextRigVMAsset

TSharedPtr<FFindInGraphResult> SFindInAnimNextRigVMAsset::MakeSearchResult(const FFindInGraphResult::FCreateParams& InParams)
{
	return MakeShared<FFindInAnimNextRigVMAssetResult>(InParams);
}

TSharedPtr<FFindInGraphGroupResult> SFindInAnimNextRigVMAsset::MakeGroupSearchResult(const FFindInGraphResult::FCreateParams& InBaseParams, const FFindInGraphGroupResult::FGroupCreateParams& InGroupParams)
{
	return MakeShared<FFindInAnimNextRigVMAssetGroupResult>(InBaseParams, InGroupParams);
}

void SFindInAnimNextRigVMAsset::GetGroupHierarchyForGraph(const UEdGraph* Graph, TArray<FFindInGraphGroupResult::FGroupCreateParams>& OutGroups) const
{
	if (!Graph)
	{
		return;
	}

	// Find owning assets, ex: SharedVariables
	UUAFRigVMAsset* OwningAsset = Graph->GetTypedOuter<UUAFRigVMAsset>();
	if (OwningAsset)
	{
		FFindInGraphGroupResult::FGroupCreateParams AssetGroup;
		AssetGroup.GroupKey = FName(*OwningAsset->GetPathName());
		AssetGroup.DisplayText = OwningAsset->GetFName().ToString();
		AssetGroup.CategoryText = LOCTEXT("AssetCategory", "Asset");
		AssetGroup.TargetObject = OwningAsset;
		AssetGroup.IconBrush = FSlateIconFinder::FindIconBrushForClass(OwningAsset->GetClass());
		OutGroups.Add(MoveTemp(AssetGroup));
	}

	// RigVM appends _SubGraph for graph names, remove that
	FString GraphName = Graph->GetFName().ToString();
	GraphName.RemoveFromEnd("_SubGraph");

	FFindInGraphGroupResult::FGroupCreateParams GraphGroup;
	GraphGroup.GroupKey = Graph->GetFName();
	GraphGroup.DisplayText = GraphName;
	GraphGroup.CategoryText = LOCTEXT("GraphCategory", "Graph");
	GraphGroup.IconBrush = FAppStyle::GetBrush(TEXT("GraphEditor.Function_16x"));

	// Open the function reference or asset if it exists, so we can open it with full UAF context
	if (CurrentFunctionReferenceNode)
	{
		GraphGroup.TargetObject = CurrentFunctionReferenceNode;
	}
	else if (OwningAsset)
	{
		GraphGroup.TargetObject = OwningAsset;
	}
	else
	{
		GraphGroup.TargetObject = Graph;
	}

	OutGroups.Add(MoveTemp(GraphGroup));
}

void SFindInAnimNextRigVMAsset::MatchTokens(const TArray<FString>& Tokens)
{
	if (TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = StaticCastSharedPtr<UE::Workspace::IWorkspaceEditor>(AssetEditorToolkitPtr.Pin()))
	{
		const Workspace::FWorkspaceDocument& FocusedDocument = WorkspaceEditor->GetFocusedWorkspaceDocument();
		if (UEdGraph* Graph = FocusedDocument.GetTypedObject<UEdGraph>())
		{
			// If we just selected a plain graph, rely on default graph search
			MatchTokensInGraph(Graph, Tokens);
		}
		else if (UUAFRigVMAsset* AnimNextRigVMAsset = FocusedDocument.GetTypedObject<UUAFRigVMAsset>())
		{
			// Note: This is where we search subgraphs in say a module
			if (UUAFRigVMAssetEditorData* AnimNextRigVMAssetEditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(AnimNextRigVMAsset))
			{
				TArray<UEdGraph*> ContainedGraphs = AnimNextRigVMAssetEditorData->GetAllEdGraphs();
				for (const UEdGraph* ContainedGraph : ContainedGraphs)
				{
					MatchTokensInGraph(ContainedGraph, Tokens);
				}
			}
		}
	}
}

bool SFindInAnimNextRigVMAsset::MatchTokensInNode(const UEdGraphNode* Node, const TArray<FString>& Tokens)
{	
	// Search all animnext node pins to see if any graphs are referenced. If so add them to the search list
	if (const UAnimNextEdGraphNode* AnimNextEdGraphNode = Cast<UAnimNextEdGraphNode>(Node))
	{
		// Search function graphs
		if (const URigVMFunctionReferenceNode* FunctionReferenceNode = Cast<URigVMFunctionReferenceNode>(AnimNextEdGraphNode->GetModelNode()))
		{
			if (FunctionReferenceNode->IsReferencedNodeLoaded())
			{
				if (const URigVMLibraryNode* FunctionDefinition = FunctionReferenceNode->LoadReferencedNode())
				{
					if (const URigVMGraph* FunctionModelGraph = FunctionDefinition->GetContainedGraph())
					{
						if (const UUAFRigVMAssetEditorData* HostEditorData = FunctionDefinition->GetTypedOuter<UUAFRigVMAssetEditorData>())
						{
							if (UEdGraph* FunctionEdGraph = Cast<UEdGraph>(HostEditorData->GetEditorObjectForRigVMGraph(FunctionModelGraph)))
							{
								TGuardValue<const URigVMFunctionReferenceNode*> CurrentFunctionValueScope(CurrentFunctionReferenceNode, FunctionReferenceNode);
								MatchTokensInGraph(FunctionEdGraph, Tokens);
							}
						}
					}
				}
			}
		}

		// Search referenced assets on pins if already loaded, don't change return value as this node still technically failed the search
		for (const UEdGraphPin* Pin : AnimNextEdGraphNode->Pins)
		{
			if (Pin->Direction == EEdGraphPinDirection::EGPD_Input)
			{
				if (URigVMPin* RigVMPin = AnimNextEdGraphNode->FindModelPinFromGraphPin(Pin))
				{
					if (UClass* PinClass = Cast<UClass>(RigVMPin->GetCPPTypeObject()))
					{
						if (PinClass->IsChildOf<UUAFRigVMAsset>() || RigVMPin->GetMetaData("GetAllowedClasses") == "/Script/UAFAnimGraph.AnimNextAnimGraphSettings:GetAllowedAssetClasses")
						{
							const FSoftObjectPath ObjectPath(RigVMPin->GetDefaultValue());
							if (UUAFRigVMAsset* AnimNextRigVMAsset = Cast<UUAFRigVMAsset>(ObjectPath.ResolveObject()))
							{
								if (UUAFRigVMAssetEditorData* AnimNextRigVMAssetEditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(AnimNextRigVMAsset))
								{
									TArray<UEdGraph*> ContainedGraphs = AnimNextRigVMAssetEditorData->GetAllEdGraphs();
									for (const UEdGraph* ContainedGraph : ContainedGraphs)
									{
										MatchTokensInGraph(ContainedGraph, Tokens);
									}
								}
							}
						}
					}
				}
			}
		}
	}

	return false;
}


/////////////////////////////////////////////////////

} // namespace UE::UAF::Editor

#undef LOCTEXT_NAMESPACE

