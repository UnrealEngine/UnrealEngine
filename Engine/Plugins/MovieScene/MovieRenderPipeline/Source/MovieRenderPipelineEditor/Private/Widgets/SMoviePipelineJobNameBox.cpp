// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SMoviePipelineJobNameBox.h"

#include "MoviePipelineQueue.h"
#include "MoviePipelineQueueSubsystem.h"
#include "Widgets/MoviePipelineQueuePanelUtils.h"

#include "Editor.h"
#include "IDetailsView.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Notifications/SErrorText.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMoviePipelineJobNameBox"

void SMoviePipelineJobNameBox::Construct(const FArguments& InArgs)
{
	WeakDetailsView = InArgs._DetailsView;

	SetVisibility(TAttribute<EVisibility>::CreateSP(this, &SMoviePipelineJobNameBox::GetNameVisibility));

	const TSharedRef<SHorizontalBox> ContentBox = SNew(SHorizontalBox);

	if (InArgs._ShowClassIcon)
	{
		ContentBox->AddSlot()
		.AutoWidth()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
			.Image_Lambda([this]()
			{
				// The icon of the job or shot being named, like the engine's name area
				const UObject* Object = GetDisplayedObject();
				return Object ? FSlateIconFinder::FindIconBrushForClass(Object->GetClass()) : nullptr;
			})
		];
	}

	// The name fills the width the host gives this widget, so long names aren't cut off in a wide panel
	ContentBox->AddSlot()
	.FillWidth(1.f)
	.VAlign(VAlign_Center)
	.Padding(8.f, 0.f, 3.f, 0.f)
	[
		SNew(SWidgetSwitcher)
		.WidgetIndex(this, &SMoviePipelineJobNameBox::GetNameWidgetIndex)

		+ SWidgetSwitcher::Slot()
		.VAlign(VAlign_Center)
		[
			SAssignNew(JobNameTextBox, SEditableTextBox)
			.Style(&FAppStyle::Get().GetWidgetStyle<FInlineEditableTextBlockStyle>("DetailsView.NameTextBlockStyle").EditableTextBoxStyle)
			.Text(this, &SMoviePipelineJobNameBox::GetJobNameText)
			.ToolTipText(LOCTEXT("JobNameTooltip", "The name of this render job. Used in burn-ins and the {job_name} output token."))
			.SelectAllTextWhenFocused(true)
			.RevertTextOnEscape(true)
			.ClearKeyboardFocusOnCommit(true)
			// An inline error widget, created up front. The default popup error opens and closes a menu, which changes the window's popup
			// overlay, and doing that during the Slate prepass crashed the editor.
			.ErrorReporting(SNew(SErrorText))
			.IsReadOnly(this, &SMoviePipelineJobNameBox::IsJobNameReadOnly)
			// No OnVerifyTextChanged: SEditableTextBox would also verify (and set errors) when the bound text changes during the Slate prepass.
			// OnJobNameChanged verifies only what the user types instead.
			.OnTextChanged(this, &SMoviePipelineJobNameBox::OnJobNameChanged)
			.OnTextCommitted(this, &SMoviePipelineJobNameBox::OnJobNameCommitted)
		]

		+ SWidgetSwitcher::Slot()
		[
			SNew(STextBlock)
			.TextStyle(FAppStyle::Get(), "DetailsView.ConstantTextBlockStyle")
			.Text(this, &SMoviePipelineJobNameBox::GetShotNameText)
		]
	];

	ChildSlot
	[
		ContentBox
	];
}

UObject* SMoviePipelineJobNameBox::GetDisplayedObject() const
{
	const TSharedPtr<IDetailsView> DetailsView = WeakDetailsView.Pin();
	if (!DetailsView)
	{
		return nullptr;
	}

	return UE::MovieRenderPipelineEditor::Private::GetSingleJobOrShot(DetailsView->GetSelectedObjects());
}

UMoviePipelineExecutorJob* SMoviePipelineJobNameBox::GetDisplayedJob() const
{
	return Cast<UMoviePipelineExecutorJob>(GetDisplayedObject());
}

UMoviePipelineExecutorShot* SMoviePipelineJobNameBox::GetDisplayedShot() const
{
	return Cast<UMoviePipelineExecutorShot>(GetDisplayedObject());
}

EVisibility SMoviePipelineJobNameBox::GetNameVisibility() const
{
	// Only a single job or shot gets a name; several selected jobs are never renamed at once
	return GetDisplayedObject() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
}

int32 SMoviePipelineJobNameBox::GetNameWidgetIndex() const
{
	return GetDisplayedJob() ? 0 : 1;
}

FText SMoviePipelineJobNameBox::GetJobNameText() const
{
	return UE::MovieRenderPipelineEditor::Private::GetJobDisplayName(GetDisplayedJob());
}

FText SMoviePipelineJobNameBox::GetShotNameText() const
{
	// The label MRQ has always shown for a shot: its outer and inner names
	if (const UMoviePipelineExecutorShot* Shot = GetDisplayedShot())
	{
		return FText::FromString(FString::Printf(TEXT("%s %s"), *Shot->OuterName, *Shot->InnerName));
	}

	return FText::GetEmpty();
}

bool SMoviePipelineJobNameBox::IsJobNameReadOnly() const
{
	const UMoviePipelineQueueSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMoviePipelineQueueSubsystem>();
	return Subsystem && Subsystem->IsRendering();
}

void SMoviePipelineJobNameBox::OnJobNameChanged(const FText& InText)
{
	// The text also changes when the bound name changes underneath the box (undo, scripts), during the Slate prepass and without focus.
	// Only the user's typing is verified, and only it may set an error.
	if (!JobNameTextBox.IsValid() || !JobNameTextBox->HasKeyboardFocus())
	{
		return;
	}

	// Pin the rename target when the user starts typing. A focus-loss commit can arrive after the details view has already switched to a
	// newly clicked job, and must not rename that job instead of the one that was edited.
	if (!EditingJob.IsValid())
	{
		EditingJob = GetDisplayedJob();
	}

	FText ErrorMessage;
	UE::MovieRenderPipelineEditor::Private::VerifyJobName(InText, ErrorMessage);
	JobNameTextBox->SetError(ErrorMessage);
}

void SMoviePipelineJobNameBox::OnJobNameCommitted(const FText& InText, ETextCommit::Type InCommitType)
{
	UMoviePipelineExecutorJob* JobToRename = EditingJob.Get();
	EditingJob.Reset();

	// The edit is over; an invalid name is refused (RenameJob verifies it) and the box reverts to the job's name
	if (JobNameTextBox.IsValid())
	{
		JobNameTextBox->SetError(FText::GetEmpty());
	}

	if (InCommitType != ETextCommit::OnCleared)
	{
		UE::MovieRenderPipelineEditor::Private::RenameJob(JobToRename, InText);
	}
}

#undef LOCTEXT_NAMESPACE
