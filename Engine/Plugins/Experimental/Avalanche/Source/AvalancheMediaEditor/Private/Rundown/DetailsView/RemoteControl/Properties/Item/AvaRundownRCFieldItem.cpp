// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaRundownRCFieldItem.h"
#include "AvaRundownRCDetailTreeNodeItem.h"
#include "AvaRundownRCFunctionItem.h"
#include "RemoteControlEntity.h"
#include "RemoteControlField.h"
#include "Rundown/DetailsView/RemoteControl/Properties/SAvaRundownRCPropertyItemRow.h"

TSharedPtr<FAvaRundownRCFieldItem> FAvaRundownRCFieldItem::CreateItem(const TSharedRef<SAvaRundownPageRemoteControlProps>& InPropertyPanel, const TSharedRef<FRemoteControlEntity>& InEntity, bool bInControlled)
{
	const UScriptStruct* EntityStruct = InEntity->GetStruct();
	if (!EntityStruct || !EntityStruct->IsChildOf<FRemoteControlField>())
	{
		return nullptr;
	}

	TSharedRef<FRemoteControlField> FieldEntity = StaticCastSharedRef<FRemoteControlField>(InEntity);

	if (FieldEntity->FieldType == EExposedFieldType::Function)
	{
		TSharedRef<FAvaRundownRCFunctionItem> FunctionItem = MakeShared<FAvaRundownRCFunctionItem>();
		FunctionItem->EntityOwnerWeak = FieldEntity;
		FunctionItem->bEntityControlled = bInControlled;
		return FunctionItem;
	}

	if (FieldEntity->FieldType == EExposedFieldType::Property)
	{
		TSharedPtr<FAvaRundownRCDetailTreeNodeItem> DetailTreeNodeItem = FAvaRundownRCDetailTreeNodeItem::CreateItem(InPropertyPanel
			, StaticCastSharedRef<FRemoteControlProperty>(InEntity)
			, bInControlled);

		// Reset Name Widget so that it defaults to the entity widget
		if (DetailTreeNodeItem.IsValid())
		{
			DetailTreeNodeItem->NodeWidgets.NameWidget.Reset();
		}

		return DetailTreeNodeItem;
	}

	return nullptr;
}

TSharedRef<ITableRow> FAvaRundownRCFieldItem::CreateWidget(const TSharedRef<SAvaRundownPageRemoteControlProps>& InPropertyPanel, const TSharedRef<STableViewBase>& InOwnerTable)
{
	return SNew(SAvaRundownRCPropertyItemRow, InPropertyPanel, InOwnerTable, SharedThis(this));
}

TSharedPtr<SWidget> FAvaRundownRCFieldItem::GetNameWidget() const
{
	return nullptr;
}
