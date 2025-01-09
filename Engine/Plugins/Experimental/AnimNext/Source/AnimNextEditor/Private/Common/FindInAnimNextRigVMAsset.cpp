// Copyright Epic Games, Inc. All Rights Reserved.

#include "FindInAnimNextRigVMAsset.h"
#include "IWorkspaceEditor.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "RigVMModel/RigVMGraph.h"
#include "EdGraph/RigVMEdGraph.h"
#include "UncookedOnlyUtils.h"
#include "GraphEditor.h"

#define LOCTEXT_NAMESPACE "FindInAnimNextRigVMAsset"

namespace UE::AnimNext::Editor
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

	if (TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = StaticCastSharedPtr<UE::Workspace::IWorkspaceEditor>(AssetEditorToolkit.Pin()))
	{		
		// See if there already is an open graph editor, if not open it. Don't just always open as that can change focus contexts from parent modules
		if (TSharedPtr<SGraphEditor> GraphEditor = SGraphEditor::FindGraphEditorForGraph(InNode->GetGraph()))
		{
			GraphEditor->JumpToNode(InNode, false);
		}
		else
		{
			WorkspaceEditor->OpenObjects({ const_cast<UEdGraph*>(InNode->GetGraph()) });
			if (TSharedPtr<SGraphEditor> NewlyOpenedGraphEditor = SGraphEditor::FindGraphEditorForGraph(InNode->GetGraph()))
			{
				NewlyOpenedGraphEditor->JumpToNode(InNode, false);
			}
		}
	}
}


//////////////////////////////////////////////////////////////////////////
// SFindInAnimNextRigVMAsset

TSharedPtr<FFindInGraphResult> SFindInAnimNextRigVMAsset::MakeSearchResult(const FFindInGraphResult::FCreateParams& InParams)
{
	return MakeShared<FFindInAnimNextRigVMAssetResult>(InParams);
}

void SFindInAnimNextRigVMAsset::MatchTokens(const TArray<FString>& Tokens)
{
	RootSearchResult.Reset();

	if (TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = StaticCastSharedPtr<UE::Workspace::IWorkspaceEditor>(AssetEditorToolkitPtr.Pin()))
	{
		TObjectPtr<UObject> FocusedDocument = WorkspaceEditor->GetFocussedDocument();
		if (UEdGraph* Graph = Cast<UEdGraph>(FocusedDocument))
		{
			// If we just selected a plain graph, rely on default graph search
			MatchTokensInGraph(Graph, Tokens);
		}
		else if (UAnimNextRigVMAsset* AnimNextRigVMAsset = Cast<UAnimNextRigVMAsset>(FocusedDocument))
		{
			// Note: This is where we search subgraphs in say a module
			if (UAnimNextRigVMAssetEditorData* AnimNextRigVMAssetEditorData = UE::AnimNext::UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(AnimNextRigVMAsset))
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
	// For now no type-specific node matching
	return false;
}


/////////////////////////////////////////////////////

} // namespace UE::AnimNext::Editor

#undef LOCTEXT_NAMESPACE

