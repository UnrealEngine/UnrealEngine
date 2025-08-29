// Copyright Epic Games, Inc. All Rights Reserved.
#include "SMegaPlantExportSelectionDialog.h"
#include "Widgets/Layout/SSeparator.h"
#include "SPrimaryButton.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Editor.h"
#include "SMegaPlantExportItem.h"
#include "MegaPlant.h"
#include "Nodes/PCGMegaPlantOutput.h"
#include "Widgets/Layout/SScrollBox.h"

#define LOCTEXT_NAMESPACE "SMegaPlantExportSelectionDialog"

void SMegaPlantExportSelectionDialog::Construct(const FArguments& InArgs)
{
	Graph = InArgs._Graph;
	
	SWindow::Construct(SWindow::FArguments()
		.Title(InArgs._Title)
		.SupportsMinimize(false)
		.SupportsMaximize(false)
		.ClientSize(FVector2D(350, 450))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot() // Add user input block
			.Padding(2, 2, 2, 4)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.FillHeight(1)
					[
						SAssignNew(ScrollBox,SScrollBox)
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Bottom)
			.Padding(8.f, 16.f)
			[
				SNew(SUniformGridPanel)
				.MinDesiredSlotWidth(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotWidth"))
				.MinDesiredSlotHeight(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotHeight"))
				.SlotPadding(FAppStyle::GetMargin("StandardDialog.SlotPadding"))
				+ SUniformGridPanel::Slot(0, 0)
				[
					SNew(SPrimaryButton)
					.Text(LOCTEXT("Export", "Export"))
					.OnClicked(this, &SMegaPlantExportSelectionDialog::OnButtonClick, EAppReturnType::Ok)
				]
				+ SUniformGridPanel::Slot(1, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("Cancel", "Cancel"))
					.ContentPadding(FAppStyle::GetMargin("StandardDialog.ContentPadding"))
					.OnClicked(this, &SMegaPlantExportSelectionDialog::OnButtonClick, EAppReturnType::Cancel)
				]
			]
		]);
	AddExportItems();
}
void SMegaPlantExportSelectionDialog::AddExportItems()
{
	ScrollBox->ClearChildren();
	
	Graph->ForEachNode([this](UPCGNode* Node)
	{
		const UPCGMegaPlantOutputSettings* OutputSettings = Cast<UPCGMegaPlantOutputSettings>(Node->GetSettings());

		if (OutputSettings)
		{
			FText OutputName = Node->GetNodeTitle(EPCGNodeTitleType::FullTitle);
	
			ScrollBox->AddSlot()
			.Padding(5)
			[
				SNew(SMegaPlantExportItem)
				.Name(OutputName)
				.OnOutputSelectionChanged(this, &SMegaPlantExportSelectionDialog::OnOutputSelectionChanged)
				.bIsSelected(OutputSettings->ExportSettings.bShouldExport)
			];
			ScrollBox->AddSlot()
			[
				SNew(SSeparator)
				.Thickness(1)
			];
		}

		return true;
	});
}
FReply SMegaPlantExportSelectionDialog::OnButtonClick(EAppReturnType::Type ButtonID)
{
	UserResponse = ButtonID;
	if (ButtonID == EAppReturnType::Cancel || ButtonID == EAppReturnType::Ok)
	{
		// Only close the window if canceling or if the ok
		RequestDestroyWindow();
	}
	else
	{
		// reset the user response in case the window is closed using 'x'.
		UserResponse = EAppReturnType::Cancel;
	}
	return FReply::Handled();
}
EAppReturnType::Type SMegaPlantExportSelectionDialog::ShowModal()
{
	GEditor->EditorAddModalWindow(SharedThis(this));
	return UserResponse;
}
void SMegaPlantExportSelectionDialog::OnOutputSelectionChanged(const FString ItemName, ECheckBoxState NewState)
{
	Graph->ForEachNode([this, &ItemName, &NewState](UPCGNode* Node)
	{
		if(ItemName == Node->GetNodeTitle(EPCGNodeTitleType::FullTitle).ToString())
		{
			if (UPCGMegaPlantOutputSettings* OutputSettings = Cast<UPCGMegaPlantOutputSettings>(Node->GetSettings()))
			{
				OutputSettings->ExportSettings.bShouldExport = NewState ==ECheckBoxState::Checked;
			}
		}
		
		return true;
	});
}
#undef LOCTEXT_NAMESPACE