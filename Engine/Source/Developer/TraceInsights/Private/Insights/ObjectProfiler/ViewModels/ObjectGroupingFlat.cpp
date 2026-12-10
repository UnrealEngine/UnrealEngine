// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectGroupingFlat.h"

#include "Internationalization/Internationalization.h"

// TraceInsightsCore
#include "InsightsCore/Common/AsyncOperationProgress.h"

// TraceInsights
#include "Insights/ObjectProfiler/Common/ObjectOwnership.h"
#include "Insights/ObjectProfiler/IAssetInfoProvider.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectNode.h"

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler::FObjectGroupingFlat"

namespace UE::Insights::ObjectProfiler
{

INSIGHTS_IMPLEMENT_RTTI(FUsedContentGroupNode)
INSIGHTS_IMPLEMENT_RTTI(FObjectAllGroupNode)
INSIGHTS_IMPLEMENT_RTTI(FObjectGroupingFlat)

////////////////////////////////////////////////////////////////////////////////////////////////////

FUsedContentGroupText FUsedContentGroupText::Get(const IAssetInfoProvider* AssetInfoProvider)
{
	FUsedContentGroupText Text;
	if (AssetInfoProvider)
	{
		Text.Name = AssetInfoProvider->GetUsedContentGroupName();
		Text.Description = AssetInfoProvider->GetUsedContentGroupDescription();
	}
	if (Text.Name.IsEmpty())
	{
		Text.Name = LOCTEXT("UsedContentGroupName", "Content used by your project");
	}
	if (Text.Description.IsEmpty())
	{
		Text.Description = FText::FormatNamed(LOCTEXT("UsedContentGroupDesc", "{GroupName}: assets in other packages that your project's actors reference. With Hide External on, they show in their own group."),
			TEXT("GroupName"), Text.Name);
	}
	return Text;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FUsedContentGroupNode::FUsedContentGroupNode(TWeakPtr<FTable> InParentTable, const FUsedContentGroupText& InText)
	: FCustomTableTreeNode(InParentTable, InText.Name)
	, Description(InText.Description)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FText FUsedContentGroupNode::GetTooltipText() const
{
	return Description;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectAllGroupNode::FObjectAllGroupNode(TWeakPtr<FTable> InParentTable, const FText& InDisplayName)
	: FCustomTableTreeNode(InParentTable, InDisplayName)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectGroupingFlat::FObjectGroupingFlat(TFunction<bool()> InIsGroupEnabled, TFunction<bool()> InIsGroupExpanded, TFunction<FUsedContentGroupText()> InGetGroupText)
	: IsGroupEnabled(MoveTemp(InIsGroupEnabled))
	, IsGroupExpanded(MoveTemp(InIsGroupExpanded))
	, GetGroupText(MoveTemp(InGetGroupText))
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingFlat::GroupNodes(const TArray<FTableTreeNodePtr>& Nodes, FTableTreeNode& ParentGroup, TWeakPtr<FTable> InParentTable, IAsyncOperationProgress& InAsyncOperationProgress) const
{
	FTreeNodeGroupingFlat::GroupNodes(Nodes, ParentGroup, InParentTable, InAsyncOperationProgress);

	if (InAsyncOperationProgress.ShouldCancelAsyncOp() || ParentGroup.GetParent().IsValid() || ParentGroup.GetChildrenCount() != 1 || !IsGroupEnabled || !IsGroupEnabled())
	{
		return;
	}

	// Taken out without touching their parent pointers, so they can go back unchanged when nothing qualifies.
	const FBaseTreeNodePtr BaseAllGroup = ParentGroup.GetChildren()[0];
	TArray<FBaseTreeNodePtr> AllChildren;
	BaseAllGroup->SwapChildrenFast(AllChildren);

	TArray<FBaseTreeNodePtr> UsedContentNodes;
	TArray<FBaseTreeNodePtr> OtherNodes;
	OtherNodes.Reserve(AllChildren.Num());
	for (const FBaseTreeNodePtr& ChildNode : AllChildren)
	{
		if (InAsyncOperationProgress.ShouldCancelAsyncOp())
		{
			return;
		}

		bool bIsUsedContent = false;
		if (ChildNode->Is<FObjectNode>())
		{
			const FObjectNode& ObjectNode = ChildNode->As<FObjectNode>();
			bIsUsedContent = ObjectOwnership::IsUsedExternalContent(ObjectNode.IsInOtherPackage(), ObjectNode.GetNumReferences());
		}
		if (bIsUsedContent)
		{
			UsedContentNodes.Add(ChildNode);
		}
		else
		{
			OtherNodes.Add(ChildNode);
		}
	}

	if (UsedContentNodes.IsEmpty())
	{
		BaseAllGroup->SwapChildrenFast(AllChildren);
		return;
	}

	const TSharedRef<FUsedContentGroupNode> UsedContentGroup = MakeShared<FUsedContentGroupNode>(InParentTable, GetGroupText ? GetGroupText() : FUsedContentGroupText::Get(nullptr));
	UsedContentGroup->SetExpansion(IsGroupExpanded && IsGroupExpanded());
	UsedContentGroup->ClearChildren(UsedContentNodes.Num());
	for (const FBaseTreeNodePtr& Node : UsedContentNodes)
	{
		UsedContentGroup->AddChildAndSetParent(Node);
	}

	// Looks like the base "All" node, and records the group. Both use the default icon, which isn't read here: GetIcon() would
	// need the Insights style while grouping.
	const TSharedRef<FObjectAllGroupNode> AllGroup = MakeShared<FObjectAllGroupNode>(InParentTable, BaseAllGroup->GetDisplayName());
	AllGroup->SetIconColor(BaseAllGroup->GetIconColor());
	AllGroup->SetColor(BaseAllGroup->GetColor());
	AllGroup->SetExpansion(BaseAllGroup->IsExpanded());
	AllGroup->ClearChildren(OtherNodes.Num() + 1);
	for (const FBaseTreeNodePtr& Node : OtherNodes)
	{
		AllGroup->AddChildAndSetParent(Node);
	}
	AllGroup->AddChildAndSetParent(UsedContentGroup);
	AllGroup->SetUsedContentGroup(UsedContentGroup);

	ParentGroup.ClearChildren(1);
	ParentGroup.AddChildAndSetParent(AllGroup);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FBaseTreeNodePtr FObjectGroupingFlat::FindUsedContentGroup(const FBaseTreeNode& Root)
{
	if (Root.GetChildrenCount() == 1 && Root.GetChildren()[0]->Is<FObjectAllGroupNode>())
	{
		return Root.GetChildren()[0]->As<FObjectAllGroupNode>().GetUsedContentGroup();
	}
	return FBaseTreeNodePtr();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
