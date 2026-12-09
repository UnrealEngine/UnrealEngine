// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConversationGraphNode.h"
#include "ConversationGraphSchema.h"
#include "ConversationGraphNode_Choice.h"
#include "ConversationGraphNode_Knot.h"
#include "ConversationGraphNode_Requirement.h"
#include "ConversationGraphNode_SideEffect.h"
#include "GraphDiffControl.h"

#include "ConversationGraphTypes.h"
#include "SConversationGraphNode.h"

#include "ConversationDatabase.h"
#include "ConversationCompiler.h"

#include "EdGraph/EdGraph.h"
#include "Kismet2/KismetEditorUtilities.h"

#include "ConversationNode.h"
#include "ConversationEditorColors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ConversationGraphNode)

#define LOCTEXT_NAMESPACE "ConversationGraph"

UConversationGraphNode::UConversationGraphNode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bHasBreakpoint = false;
	bIsBreakpointEnabled = false;
	bDebuggerMarkCurrentlyActive = false;
	bDebuggerMarkPathActive = false;
	bDebuggerMarkBreakpointTrigger = false;
	bDebuggerHasRequirementResult = false;
	DebuggerRequirementResult = EConversationRequirementResult::Passed;
}

bool UConversationGraphNode::CanCreateUnderSpecifiedSchema(const UEdGraphSchema* DesiredSchema) const
{
	check(DesiredSchema);
	return DesiredSchema->GetClass()->IsChildOf(UConversationGraphSchema::StaticClass());
}

namespace UE::ConversationGraph::Private
{
	/** A subnode kind for the diff: each kind is matched among its own so the messages name it. */
	struct FSubNodeKind
	{
		TSubclassOf<UConversationGraphNode> GraphNodeClass;
		FText DisplayName;
	};

	// the last kind is UConversationGraphNode itself; a subnode of any other class is left out of every bucket
	TConstArrayView<FSubNodeKind> GetSubNodeKinds()
	{
		static const FSubNodeKind Kinds[] =
		{
			{ UConversationGraphNode_Requirement::StaticClass(), LOCTEXT("RequirementDiffDisplayName", "Requirement") },
			{ UConversationGraphNode_Choice::StaticClass(), LOCTEXT("ChoiceDiffDisplayName", "Choice") },
			{ UConversationGraphNode_SideEffect::StaticClass(), LOCTEXT("SideEffectDiffDisplayName", "Side Effect") },
			{ UConversationGraphNode::StaticClass(), LOCTEXT("SubNodeDiffDisplayName", "Subnode") },
		};
		return Kinds;
	}

	TArray<UEdGraphNode*> SubNodesOfKind(const UConversationGraphNode& Owner, int32 KindIndex)
	{
		TArray<UEdGraphNode*> Result;
		const TConstArrayView<FSubNodeKind> Kinds = GetSubNodeKinds();
		for (UAIGraphNode* SubNode : Owner.SubNodes)
		{
			if (!SubNode)
			{
				continue;
			}
			int32 FirstMatchingKind = 0;
			while (FirstMatchingKind < Kinds.Num() && !SubNode->IsA(Kinds[FirstMatchingKind].GraphNodeClass))
			{
				++FirstMatchingKind;
			}
			if (FirstMatchingKind == KindIndex)
			{
				Result.Add(SubNode);
			}
		}
		return Result;
	}

	/** Pairs old and new subnodes exactly (same GUID) first, then softly (same class and title) among what is left on both sides. */
	TArray<FGraphDiffControl::FNodeMatch> MatchSubNodes(TConstArrayView<UEdGraphNode*> OldSubNodes, TConstArrayView<UEdGraphNode*> NewSubNodes)
	{
		TArray<FGraphDiffControl::FNodeMatch> NodeMatches;
		TSet<const UEdGraphNode*> MatchedOldNodes;
		// every exact match first, so a soft match can never steal a node whose exact partner comes later in the list
		TArray<UEdGraphNode*> Unmatched;
		for (UEdGraphNode* NewSubNode : NewSubNodes)
		{
			UEdGraphNode* const* OldSubNode = OldSubNodes.FindByPredicate([NewSubNode, &MatchedOldNodes](UEdGraphNode* Candidate)
			{
				return !MatchedOldNodes.Contains(Candidate) && FGraphDiffControl::IsNodeMatch(Candidate, NewSubNode, /*bExactOnly*/ true);
			});
			if (OldSubNode)
			{
				FGraphDiffControl::FNodeMatch& Match = NodeMatches.AddDefaulted_GetRef();
				Match.NewNode = NewSubNode;
				Match.OldNode = *OldSubNode;
				MatchedOldNodes.Add(*OldSubNode);
			}
			else
			{
				Unmatched.Add(NewSubNode);
			}
		}
		for (UEdGraphNode* NewSubNode : Unmatched)
		{
			FGraphDiffControl::FNodeMatch& Match = NodeMatches.AddDefaulted_GetRef();
			Match.NewNode = NewSubNode;
			for (UEdGraphNode* OldSubNode : OldSubNodes)
			{
				if (!MatchedOldNodes.Contains(OldSubNode) && FGraphDiffControl::IsNodeMatch(OldSubNode, NewSubNode, /*bExactOnly*/ false))
				{
					Match.OldNode = OldSubNode;
					MatchedOldNodes.Add(OldSubNode);
					break;
				}
			}
		}
		return NodeMatches;
	}

	void DiffSubNodes(const FText& NodeTypeDisplayName, TConstArrayView<UEdGraphNode*> OldSubNodes, TConstArrayView<UEdGraphNode*> NewSubNodes
		, FDiffResults& Results)
	{
		const TArray<FGraphDiffControl::FNodeMatch> NodeMatches = MatchSubNodes(OldSubNodes, NewSubNodes);
		TSet<const UEdGraphNode*> MatchedOldNodes;
		for (const FGraphDiffControl::FNodeMatch& Match : NodeMatches)
		{
			MatchedOldNodes.Add(Match.OldNode);
		}

		FGraphDiffControl::FNodeDiffContext AdditiveDiffContext;
		AdditiveDiffContext.NodeTypeDisplayName = NodeTypeDisplayName;
		AdditiveDiffContext.bIsRootNode = false;
		for (const FGraphDiffControl::FNodeMatch& Match : NodeMatches)
		{
			// a match without an old node reports the new one as added
			Match.Diff(AdditiveDiffContext, Results);
		}

		FGraphDiffControl::FNodeDiffContext SubtractiveDiffContext = AdditiveDiffContext;
		SubtractiveDiffContext.DiffMode = FGraphDiffControl::EDiffMode::Subtractive;
		SubtractiveDiffContext.DiffFlags = FGraphDiffControl::EDiffFlags::NodeExistance;
		for (UEdGraphNode* OldSubNode : OldSubNodes)
		{
			if (!MatchedOldNodes.Contains(OldSubNode))
			{
				FGraphDiffControl::FNodeMatch Removed;
				Removed.NewNode = OldSubNode;
				Removed.Diff(SubtractiveDiffContext, Results);
			}
		}
	}
}

void UConversationGraphNode::FindDiffs(UEdGraphNode* OtherNode, FDiffResults& Results)
{
	Super::FindDiffs(OtherNode, Results);

	// FNodeMatch::Diff calls this on the old node with the new one as OtherNode
	UConversationGraphNode* NewGraphNode = Cast<UConversationGraphNode>(OtherNode);
	if (!NewGraphNode)
	{
		return;
	}
	using namespace UE::ConversationGraph::Private;
	const TConstArrayView<FSubNodeKind> Kinds = GetSubNodeKinds();
	for (int32 KindIndex = 0; KindIndex < Kinds.Num(); ++KindIndex)
	{
		DiffSubNodes(Kinds[KindIndex].DisplayName, SubNodesOfKind(*this, KindIndex), SubNodesOfKind(*NewGraphNode, KindIndex), Results);
	}
}

FName UConversationGraphNode::GetNameIcon() const
{
	if (const UConversationNode* RuntimeNode = Cast<const UConversationNode>(NodeInstance))
	{
		return RuntimeNode->GetNodeIconName();
	}

	return FName("BTEditor.Graph.BTNode.Icon");
}

bool UConversationGraphNode::IsOutBoundConnectionAllowed(const UConversationGraphNode* OtherNode, FText& OutErrorMessage) const
{
	if (!OtherNode)
	{
		return false;
	}

	if (const UConversationNodeWithLinks* MyTaskNode = GetRuntimeNode<UConversationNodeWithLinks>())
	{
		if (const UConversationNodeWithLinks* OtherTaskNode = OtherNode->GetRuntimeNode<UConversationNodeWithLinks>())
		{
			return MyTaskNode->IsOutBoundConnectionAllowed(OtherTaskNode, OutErrorMessage);
		}
	}

	return true;
}

bool UConversationGraphNode::IsOutBoundConnectionAllowed(const UConversationGraphNode_Knot* KnotNode, FText& OutErrorMessage) const
{
	if (!KnotNode)
	{
		return false;
	}

	if (const UConversationNodeWithLinks* MyTaskNode = GetRuntimeNode<UConversationNodeWithLinks>())
	{
		TArray<UConversationGraphNode*> GraphNodes;
		KnotNode->GatherAllOutBoundGraphNodes(GraphNodes);

		for (const UConversationGraphNode* OtherNode : GraphNodes)
		{
			if (const UConversationNodeWithLinks* OtherTaskNode = OtherNode->GetRuntimeNode<UConversationNodeWithLinks>())
			{
				if (!MyTaskNode->IsOutBoundConnectionAllowed(OtherTaskNode, OutErrorMessage))
				{
					return false;
				}
			}
		}
	}

	return true;
}

FText UConversationGraphNode::GetDescription() const
{
	if (const UConversationNode* RuntimeNode = Cast<const UConversationNode>(NodeInstance))
	{
		if (!RuntimeNode->ShowPropertyEditors())
		{
			return RuntimeNode->GetStaticDescription();
		}
		else
		{
			return FText::GetEmpty();
		}
	}

	return Super::GetDescription();
}

FText UConversationGraphNode::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	if (const UConversationNode* RuntimeNode = Cast<const UConversationNode>(NodeInstance))
	{
		return RuntimeNode->GetDisplayNameText();
	}

	if (!ClassData.GetClassName().IsEmpty())
	{
		FString StoredClassName = ClassData.GetClassName();
		StoredClassName.RemoveFromEnd(TEXT("_C"));

		return FText::Format(NSLOCTEXT("ConversationGraph", "NodeClassError", "Class {0} not found, make sure it's saved!"), FText::FromString(StoredClassName));
	}

	return Super::GetNodeTitle(TitleType);
}

FLinearColor UConversationGraphNode::GetNodeBodyTintColor() const
{
	return ConversationEditorColors::NodeBody::Default;
}

UObject* UConversationGraphNode::GetJumpTargetForDoubleClick() const
{
	return (NodeInstance != nullptr) ? NodeInstance->GetClass() : nullptr;
}

bool UConversationGraphNode::CanJumpToDefinition() const
{
	return GetJumpTargetForDoubleClick() != nullptr;
}

void UConversationGraphNode::JumpToDefinition() const
{
	if (UObject* HyperlinkTarget = GetJumpTargetForDoubleClick())
	{
		FKismetEditorUtilities::BringKismetToFocusAttentionOnObject(HyperlinkTarget);
	}

	//GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(ReferencePath.GetAssetPathString());
}

void UConversationGraphNode::RequestRebuildConversation()
{
	FConversationCompiler::RebuildBank(Cast<UConversationDatabase>(GetGraph()->GetOuter()));
}

TSharedPtr<SGraphNode> UConversationGraphNode::CreateVisualWidget()
{
	return SNew(SConversationGraphNode, this);
}

#undef LOCTEXT_NAMESPACE

