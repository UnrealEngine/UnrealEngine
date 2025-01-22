// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaRundownRCDetailTreeNodeItem.h"
#include "IPropertyRowGenerator.h"
#include "IRemoteControlPropertyHandle.h"
#include "RemoteControlField.h"
#include "Rundown/DetailsView/RemoteControl/Properties/AvaRundownPageRemoteControlWidgetUtils.h"
#include "Rundown/DetailsView/RemoteControl/Properties/SAvaRundownPageRemoteControlProps.h"

TSharedPtr<FAvaRundownRCDetailTreeNodeItem> FAvaRundownRCDetailTreeNodeItem::CreateItem(const TSharedRef<SAvaRundownPageRemoteControlProps>& InPropertyPanel
	, const TSharedRef<FRemoteControlProperty>& InPropertyEntity
	, bool bInControlled)
{
	TSharedPtr<IRemoteControlPropertyHandle> PropertyHandle = InPropertyEntity->GetPropertyHandle();
	if (!PropertyHandle.IsValid())
	{
		return nullptr;
	}

	TArray<UObject*> Objects = InPropertyEntity->GetBoundObjects();
	if (Objects.IsEmpty())
	{
		return nullptr;
	}

	TSharedRef<FAvaRundownRCDetailTreeNodeItem> PropertyItem = MakeShared<FAvaRundownRCDetailTreeNodeItem>();
	PropertyItem->EntityOwnerWeak = InPropertyEntity;
	PropertyItem->bEntityControlled = bInControlled;

	TSharedRef<IPropertyRowGenerator> Generator = InPropertyPanel->FindOrAddGenerator(Objects[0]);

	TSharedPtr<IDetailTreeNode> Node = FAvaRundownPageRemoteControlWidgetUtils::FindNode(Generator->GetRootTreeNodes()
		, PropertyHandle->GetProperty()
		, FAvaRundownPageRemoteControlWidgetUtils::EFindNodeMethod::Path);

	PropertyItem->Initialize(Node);
	return PropertyItem;
}

void FAvaRundownRCDetailTreeNodeItem::Initialize(TSharedPtr<IDetailTreeNode> InDetailTreeNode)
{
	DetailTreeNode = InDetailTreeNode;

	if (DetailTreeNode.IsValid())
	{
		NodeWidgets = DetailTreeNode->CreateNodeWidgets();
	}

	RefreshChildren();
}

TSharedPtr<SWidget> FAvaRundownRCDetailTreeNodeItem::GetNameWidget() const
{
	return NodeWidgets.NameWidget;
}

TSharedPtr<SWidget> FAvaRundownRCDetailTreeNodeItem::GetValueWidget() const
{
	return NodeWidgets.WholeRowWidget.IsValid()
		? NodeWidgets.WholeRowWidget
		: NodeWidgets.ValueWidget;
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
