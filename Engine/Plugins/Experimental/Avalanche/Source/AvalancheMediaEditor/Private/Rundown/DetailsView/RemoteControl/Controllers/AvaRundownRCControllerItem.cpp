// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaRundownRCControllerItem.h"
#include "Controller/RCController.h"
#include "IRemoteControlUIModule.h"
#include "RCVirtualProperty.h"
#include "SAvaRundownRCControllerItemRow.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define LOCTEXT_NAMESPACE "AvaRundownRCControllerItem"

FAvaRundownRCControllerItem::FAvaRundownRCControllerItem(int32 InInstanceIndex, FName InAssetName, URCController* InController, const TSharedRef<IDetailTreeNode>& InTreeNode)
{
	AssetName = InAssetName;
	InstanceIndex = InInstanceIndex;

	Controller = InController;
	
	if (InController)
	{
		DisplayIndex = InController->DisplayIndex;
		
		const FName DisplayName = InController->DisplayName.IsNone()
			? InController->PropertyName
			: InController->DisplayName;
		
		DisplayNameText = FText::FromName(DisplayName);

		{
			// Build formatted tool tip lines with information from the controller.
			TArray<FText> ToolTipLines;
			ToolTipLines.Reserve(5 + InController->Metadata.Num());

			ToolTipLines.Add(FText::Format(LOCTEXT("Controller_ToolTipLine_Name", "Name: \"{0}\""), FText::FromString(InController->PropertyName.ToString())));
			ToolTipLines.Add(FText::Format(LOCTEXT("Controller_ToolTipLine_Id", "Id: {0}"), FText::FromString(InController->Id.ToString())));
			if (!InController->FieldId.IsNone())
			{
				ToolTipLines.Add(FText::Format(LOCTEXT("Controller_ToolTipLine_FieldId", "FieldId: \"{0}\""), FText::FromString(InController->FieldId.ToString())));
			}
			if (!InController->Description.IsEmpty())
			{
				ToolTipLines.Add(FText::Format(LOCTEXT("Controller_ToolTipLine_Desc", "Description: {0}"), InController->Description));
			}
			ToolTipLines.Add(FText::Format(LOCTEXT("Controller_ToolTipLine_DisplayIndex", "Display Index: {0}"), InController->DisplayIndex));

			for (const TPair<FName, FString>& MetaDataEntry : InController->Metadata)
			{
				if (!MetaDataEntry.Value.IsEmpty())
				{
					ToolTipLines.Add(FText::Format(LOCTEXT("Controller_ToolTipLine_Metadata", "Metadata: \"{0}\", Value: \"{1}\""),
						FText::FromName(MetaDataEntry.Key), FText::FromString(MetaDataEntry.Value)));
				}
			}

			ToolTipText = FText::Join(LOCTEXT("Controller_ToolTipLine_Delimiter", "\n"), ToolTipLines);
		}
		
		NodeWidgets = InTreeNode->CreateNodeWidgets();

		// Check if the Controller has a custom widget. In that case, overwrite the value widget with it
		if (const TSharedPtr<SWidget>& CustomControllerWidget = IRemoteControlUIModule::Get().CreateCustomControllerWidget(InController, InTreeNode->CreatePropertyHandle()))
		{
			NodeWidgets.ValueWidget = CustomControllerWidget;
		}
	}
}

TSharedRef<ITableRow> FAvaRundownRCControllerItem::CreateWidget(TSharedRef<SAvaRundownRCControllerPanel> InControllerPanel, const TSharedRef<STableViewBase>& InOwnerTable) const
{
	return SNew(SAvaRundownRCControllerItemRow, InControllerPanel, InOwnerTable, SharedThis(this));
}

URCController* FAvaRundownRCControllerItem::GetController() const
{
	return Controller.Get();
}

#undef LOCTEXT_NAMESPACE