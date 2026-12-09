// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SMetaHumanGeometryExportToolWidget.h"

#include "Tools/MetaHumanGeometryExportInteractiveTool.h"
#include "IDetailsView.h"
#include "Input/Reply.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMetaHumanGeometryExportToolWidget"

void SMetaHumanGeometryExportToolWidget::Construct(const FArguments& InArgs, UMetaHumanGeometryExportInteractiveTool* InTool)
{
	Tool = InTool;
	FDetailsViewArgs Args;
	Args.bUpdatesFromSelection = false;
	Args.bLockable = false;
	Args.bHideSelectionTip = true;
	Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsView = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).CreateDetailView(Args);
	if (UMetaHumanGeometryExportInteractiveTool* ExportTool = Tool.Get(); ExportTool && ExportTool->Properties)
	{
		DetailsView->SetObject(ExportTool->Properties);
	}

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			DetailsView.ToSharedRef()
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
			.Padding(10.0f)
			[
				SNew(SBox)
				.HeightOverride(40.0f)
				.ToolTipText_Lambda([this]()
				{
					FText Reason;
					if (UMetaHumanGeometryExportInteractiveTool* ExportTool = Tool.Get())
					{
						ExportTool->CanExport(Reason);
					}
					return Reason;
				})
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("FlatButton.Success"))
					.IsEnabled_Lambda([this]()
					{
						FText Reason;
						return Tool.IsValid() && Tool->CanExport(Reason);
					})
					.OnClicked_Lambda([this]()
					{
						if (UMetaHumanGeometryExportInteractiveTool* ExportTool = Tool.Get())
						{
							ExportTool->Export();
						}
						return FReply::Handled();
					})
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(LOCTEXT("Export", "Export"))
					]
				]
			]
		]
	];
}

#undef LOCTEXT_NAMESPACE
