// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCineAssemblyConfigWindow.h"

#include "Editor.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ShotsEditorStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCineAssemblyConfigWindow"

void SCineAssemblyConfigWindow::Construct(const FArguments& InArgs, UCineAssembly* InCineAssembly, ECineAssemblyConfigMode InConfigMode)
{
	CineAssemblyToConfigure = InCineAssembly;
	Mode = InConfigMode;

	// When creating a new CineAssembly, initialize its Level to the currently open level
	if (Mode == ECineAssemblyConfigMode::CreateNew)
	{
		UWorld* CurrentWorld = GEditor->GetEditorWorldContext().World();
		CineAssemblyToConfigure->Level = FSoftObjectPath(CurrentWorld);
	}

	const FVector2D DefaultWindowSize = FVector2D(1400, 750);

	FText WindowTitle;
	if (Mode == ECineAssemblyConfigMode::CreateNew)
	{
		WindowTitle = LOCTEXT("WindowTitleCreateNew", "Create Cine Assembly");
	}
	else if (Mode == ECineAssemblyConfigMode::Edit)
	{
		WindowTitle = LOCTEXT("WindowTitleEdit", "Edit Cine Assembly");
	}

	SWindow::Construct(SWindow::FArguments()
		.Title(WindowTitle)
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
								.Value(0.7f)
								[
									MakeCineTemplatePanel()
								]

								+ SSplitter::Slot()
								.Value(0.3f)
								[
									MakeInfoPanel()
								]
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
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeCineTemplatePanel()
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

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeInfoPanel()
{
	// TODO: Remove this when all of the tab content has been implemented
	auto BuildStubWidget = [](const FString& StubText) -> TSharedRef<SWidget>
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(StubText))
				];
		};

	TabSwitcher = SNew(SWidgetSwitcher)
		+ SWidgetSwitcher::Slot()
			[ BuildStubWidget("OVERVIEW TAB CONTENT") ]

		+ SWidgetSwitcher::Slot()
			[ MakeDetailsWidget() ]

		+ SWidgetSwitcher::Slot()
			[ BuildStubWidget("HIERARCHY TAB CONTENT") ]

		+ SWidgetSwitcher::Slot()
			[ MakeNotesWidget() ];

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SSegmentedControl<int32>)
				.Value(0)
				.OnValueChanged_Lambda([Switcher = TabSwitcher](int32 NewValue)
				{
					Switcher->SetActiveWidgetIndex(NewValue);
				})

				+ SSegmentedControl<int32>::Slot(0)
				.Text(LOCTEXT("OverviewTab", "Overview"))
				.Icon(FSlateIcon(FShotsEditorStyle::StyleName, "Icons.Animation").GetIcon())

				+ SSegmentedControl<int32>::Slot(1)
				.Text(LOCTEXT("DetailsTab", "Details"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Details").GetIcon())

				+ SSegmentedControl<int32>::Slot(2)
				.Text(LOCTEXT("HierarchyTab", "Hierarchy"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderClosed").GetIcon())

				+ SSegmentedControl<int32>::Slot(3)
				.Text(LOCTEXT("NotesTab", "Notes"))
				.Icon(FSlateIcon(FShotsEditorStyle::StyleName, "Icons.Notes").GetIcon())
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.HAlign(HAlign_Fill)
		[
			TabSwitcher.ToSharedRef()
		];
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeDetailsWidget()
{
	FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;

	TSharedRef<IDetailsView> DetailsView = PropertyEditor.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObject(CineAssemblyToConfigure, true);

	return DetailsView;
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeNotesWidget()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.Padding(16.0f)
		.AutoHeight()
		.HAlign(HAlign_Left)
		[
			SNew(STextBlock)
				.Text(LOCTEXT("NoteInstructions", "The following notes will be stored on the shot. This can also be edited later."))
				.AutoWrapText(true)
		]

		+ SVerticalBox::Slot()
		[
			SNew(SBorder)
				.BorderImage(FShotsEditorStyle::Get().GetBrush("Borders.Background"))
				.Padding(16.0f)
				[
					SNew(SMultiLineEditableText)
						.HintText(LOCTEXT("NoteHintText", "What initial notes do you have about this shot?\nYou can always add more later."))
						.Text_Lambda([this]()
						{ 
							return FText::FromString(CineAssemblyToConfigure->AssemblyNote); 
						})
						.OnTextCommitted_Lambda([this](const FText& InText, ETextCommit::Type InCommitType)
						{
							CineAssemblyToConfigure->Modify();
							CineAssemblyToConfigure->AssemblyNote = InText.ToString();
						})
				]
		];
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeButtonsPanel()
{
	if (Mode == ECineAssemblyConfigMode::CreateNew)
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
							.OnClicked(this, &SCineAssemblyConfigWindow::OnCreateAssetClicked)
					]

				+ SHorizontalBox::Slot()
					.MinWidth(118.0f)
					.MaxWidth(118.0f)
					.VAlign(VAlign_Center)
					[
						SNew(SButton)
							.Text(LOCTEXT("CancelButton", "Cancel"))
							.HAlign(HAlign_Center)
							.OnClicked(this, &SCineAssemblyConfigWindow::OnCancelClicked)
					]
			];
	}

	return SNullWidget::NullWidget;
}

FReply SCineAssemblyConfigWindow::OnCreateAssetClicked()
{
	bShouldCreateNewAsset = true;
	RequestDestroyWindow();
	return FReply::Handled();
}

FReply SCineAssemblyConfigWindow::OnCancelClicked()
{
	bShouldCreateNewAsset = false;
	RequestDestroyWindow();
	return FReply::Handled();
}


#undef LOCTEXT_NAMESPACE
