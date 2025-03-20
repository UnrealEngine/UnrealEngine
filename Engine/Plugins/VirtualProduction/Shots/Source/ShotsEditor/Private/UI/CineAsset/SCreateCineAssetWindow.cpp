// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCreateCineAssetWindow.h"

#include "Editor.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ShotsEditorStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCreateCineAssetWindow"

void SCreateCineAssetWindow::Construct(const FArguments& InArgs)
{
	UWorld* CurrentWorld = GEditor->GetEditorWorldContext().World();
	CineAssetProperties.Level = FSoftObjectPath(CurrentWorld);

	const FVector2D DefaultWindowSize = FVector2D(1400, 750);

	SWindow::Construct(SWindow::FArguments()
		.Title((LOCTEXT("CineAssetCreationWindowTitle", "Create Cine Asset")))
		.SizingRule(ESizingRule::UserSized)
		.ClientSize(DefaultWindowSize)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		[
			SNew(SBorder)
				.BorderImage(FShotsEditorStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
						[
							SNew(SSplitter)
								.Orientation(Orient_Horizontal)
								.PhysicalSplitterHandleSize(2.0f)

								+SSplitter::Slot()
								.Value(0.5f)
								.Expose(CineTemplatePanelSlot)

								+ SSplitter::Slot()
								.Value(0.5f)
								.Expose(DetailsPanelSlot)
						]

					+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(SSeparator)
								.Orientation(Orient_Horizontal)
								.Thickness(2.0f)
						]

					+ SVerticalBox::Slot()
						.AutoHeight()
						[
							MakeButtonsPanel()
						]
				]
		]);

	CineTemplatePanelSlot->AttachWidget(MakeCineTemplatePanel());
	DetailsPanelSlot->AttachWidget(MakeDetailsPanel());
}

TSharedRef<SWidget> SCreateCineAssetWindow::MakeCineTemplatePanel()
{
	// TODO: Fill in this stubbed out panel
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.HAlign(HAlign_Center)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(LOCTEXT("CineTemplatePanel", "CINE TEMPLATE PANEL"))
				]
		];
}

TSharedRef<SWidget> SCreateCineAssetWindow::MakeDetailsPanel()
{
	FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

	TSharedRef<FStructOnScope> CineAssetPropertiesStructOnScope = MakeShared<FStructOnScope>(FCineAssetProperties::StaticStruct(), reinterpret_cast<uint8*>(&CineAssetProperties));

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;

	FStructureDetailsViewArgs StructureDetailsViewArgs;

	TSharedPtr<IStructureDetailsView> PropsStructureDetailsView = PropertyEditor.CreateStructureDetailView(DetailsViewArgs, StructureDetailsViewArgs, CineAssetPropertiesStructOnScope);
	TSharedPtr<SWidget> DetailsWidget = PropsStructureDetailsView->GetWidget();

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.HAlign(HAlign_Fill)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Top)
				[
					DetailsWidget.ToSharedRef()
				]
		];
}


TSharedRef<SWidget> SCreateCineAssetWindow::MakeButtonsPanel()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
		.Padding(16.0f)
		.HAlign(HAlign_Right)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
				.MinWidth(118.0f)
				.MaxWidth(118.0f)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SButton)
						.Text(LOCTEXT("CreateAssetButton", "Create Asset"))
						.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
						.HAlign(HAlign_Center)
						.OnClicked(this, &SCreateCineAssetWindow::OnCreateAssetClicked)
				]

			+ SHorizontalBox::Slot()
				.MinWidth(118.0f)
				.MaxWidth(118.0f)
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
						.Text(LOCTEXT("CancelButton", "Cancel"))
						.HAlign(HAlign_Center)
						.OnClicked(this, &SCreateCineAssetWindow::OnCancelClicked)
				]
		];
}

FReply SCreateCineAssetWindow::OnCreateAssetClicked()
{
	bShouldCreateNewAsset = true;
	RequestDestroyWindow();
	return FReply::Handled();
}

FReply SCreateCineAssetWindow::OnCancelClicked()
{
	bShouldCreateNewAsset = false;
	RequestDestroyWindow();
	return FReply::Handled();
}


#undef LOCTEXT_NAMESPACE
