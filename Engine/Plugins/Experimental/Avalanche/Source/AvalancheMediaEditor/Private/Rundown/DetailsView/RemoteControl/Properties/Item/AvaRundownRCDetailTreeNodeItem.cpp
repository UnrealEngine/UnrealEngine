// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaRundownRCDetailTreeNodeItem.h"
#include "DetailLayoutBuilder.h"
#include "IRemoteControlPropertyHandle.h"
#include "RemoteControlField.h"
#include "Rundown/DetailsView/RemoteControl/Properties/AvaRundownPageRCObject.h"
#include "Rundown/DetailsView/RemoteControl/Properties/SAvaRundownPageRemoteControlProps.h"

TSharedPtr<FAvaRundownRCDetailTreeNodeItem> FAvaRundownRCDetailTreeNodeItem::CreateItem(const TSharedRef<SAvaRundownPageRemoteControlProps>& InPropertyPanel
	, const TSharedRef<FRemoteControlProperty>& InPropertyEntity
	, bool bInControlled)
{
	TArray<UObject*> Objects = InPropertyEntity->GetBoundObjects();
	if (Objects.IsEmpty())
	{
		return nullptr;
	}

	FAvaRundownPageRCObject& PageRCObject = InPropertyPanel->FindOrAddPageRCObject(Objects[0]);

	TSharedPtr<IDetailTreeNode> PropertyNode = PageRCObject.FindTreeNode(InPropertyEntity->FieldPathInfo);
	if (!PropertyNode.IsValid())
	{
		return nullptr;
	}

	TSharedRef<FAvaRundownRCDetailTreeNodeItem> PropertyItem = MakeShared<FAvaRundownRCDetailTreeNodeItem>();
	PropertyItem->EntityOwnerWeak = InPropertyEntity;
	PropertyItem->bEntityControlled = bInControlled;
	PropertyItem->Initialize(PropertyNode.ToSharedRef());

	PropertyItem->NodeWidgets.NameWidget = SNew(STextBlock)
		.Margin(FMargin(8.f, 2.f, 0.f, 2.f))
		.Text(FText::FromName(InPropertyEntity->GetLabel()))
		.Font(IDetailLayoutBuilder::GetDetailFont());

	return PropertyItem;
}

void FAvaRundownRCDetailTreeNodeItem::Initialize(TSharedRef<IDetailTreeNode> InDetailTreeNode)
{
	DetailTreeNode = InDetailTreeNode;
	NodeWidgets = InDetailTreeNode->CreateNodeWidgets();
	RefreshChildren();
}

void FAvaRundownRCDetailTreeNodeItem::RefreshChildren()
{
	Children.Reset();
	if (!DetailTreeNode.IsValid())
	{
		return;
	}

	TArray<TSharedRef<IDetailTreeNode>> ChildNodes;
	DetailTreeNode->GetChildren(ChildNodes);

	Children.Reserve(ChildNodes.Num());

	for (const TSharedRef<IDetailTreeNode>& ChildNode : ChildNodes)
	{
		TSharedRef<FAvaRundownRCDetailTreeNodeItem> ChildPropertyItem = MakeShared<FAvaRundownRCDetailTreeNodeItem>();
		ChildPropertyItem->EntityOwnerWeak = EntityOwnerWeak;
		ChildPropertyItem->bEntityControlled = bEntityControlled;
		ChildPropertyItem->Initialize(ChildNode);
		Children.Add(MoveTemp(ChildPropertyItem));
	}
}
