// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSequencerMarkerImportDialog.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SButton.h"
#include "SPrimaryButton.h"
#include "Styling/AppStyle.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Editor.h"

#define LOCTEXT_NAMESPACE "SSequencerMarkerImportDialog"

FSequencerMarkerImportConfig SSequencerMarkerImportDialog::GetMarkerImportOptions(const TArray<FMarkerProviderEntry>& AvailableMarkers)
{
	const FVector2D DEFAULT_WINDOW_SIZE = FVector2D(600, 700);

	/** Create the window to host our package dialog widget */
	TSharedRef<SWindow> ImportMarkerOptionsWindow = SNew(SWindow)
		.Title(FText::FromString("Import Markers"))
		.SizingRule(ESizingRule::Autosized);

	/** Set the content of the window to our package dialog widget */
	TSharedRef<SSequencerMarkerImportDialog> MarkerImportDialog =
		SNew(SSequencerMarkerImportDialog, AvailableMarkers);

	ImportMarkerOptionsWindow->SetContent(MarkerImportDialog);

	/** Show the dialog window as a modal window */
	GEditor->EditorAddModalWindow(ImportMarkerOptionsWindow);

	return MarkerImportDialog->GetResult();
}

void SSequencerMarkerImportDialog::Construct(const FArguments& InArgs, const TArray<FMarkerProviderEntry>& AvailableMarkers)
{
	TSharedPtr<SScrollBox> MarkerList;

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(16.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Explanation", "The imported music map contains timeline markers..."))
		]
		+ SVerticalBox::Slot()
		.MinHeight(300)
		.MaxHeight(300)
		.Padding(16.f,0.f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
			.Padding(8.f, 0.f)
			[
				SAssignNew(MarkerList, SScrollBox)
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(16.0f, 3.0f)
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SCheckBox)
				.IsChecked(false)
				.OnCheckStateChanged_Lambda(
					[this](ECheckBoxState NewCheckedState)
					{
						Result.bClearPreviouslyImported = NewCheckedState == ECheckBoxState::Checked ? true : false;
					}
				)
				[
					SNew(STextBlock).Text(LOCTEXT("ClearExistingMarkers", "Clear Previously Imported Markers"))
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding(16.0f, 3.0f)
		[
			SNew(SHorizontalBox)

			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			.Padding(8, 0)
			[
				SNew(SPrimaryButton)
				.Text(LOCTEXT("ImportButtonText", "Import"))
				.OnClicked(this, &SSequencerMarkerImportDialog::DoImport)
			]

			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			[
				SNew(SButton)
				.Text(LOCTEXT("CancelButtonText", "Cancel"))
				.OnClicked(this, &SSequencerMarkerImportDialog::Cancel)
			]
		]
	];

	for (const FMarkerProviderEntry& Marker : AvailableMarkers)
	{
		MarkerList->AddSlot()
		[
			SNew(STextBlock)
				.Text(FText::FromString(Marker.Label))
		];
	}
}

FReply SSequencerMarkerImportDialog::Cancel()
{
	TSharedRef<SWindow> ParentWindow = FSlateApplication::Get().FindWidgetWindow( AsShared() ).ToSharedRef();
	FSlateApplication::Get().RequestDestroyWindow( ParentWindow );
	return FReply::Handled();
}

FReply SSequencerMarkerImportDialog::DoImport()
{
	Result.bImport = true;
	return Cancel();
}


#undef LOCTEXT_NAMESPACE