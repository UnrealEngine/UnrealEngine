// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SSequenceValidatorResults.h"

#include "Editor.h"
#include "ILevelSequenceEditorToolkit.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "Misc/ScopedSlowTask.h"
#include "MovieSceneSection.h"
#include "MovieSceneSequence.h"
#include "MovieSceneSequenceID.h"
#include "MovieSceneTrack.h"
#include "SequenceValidatorStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Validation/SequenceValidationResult.h"
#include "Validation/SequenceValidator.h"

#define LOCTEXT_NAMESPACE "SSequenceValidatorResults"

namespace UE::Sequencer
{

class SSequenceValidatorResultEntry : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SSequenceValidatorResultEntry)
	{}
		SLATE_ARGUMENT(TSharedPtr<FSequenceValidationResult>, Item)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	const FSlateBrush* GetIcon() const;
	FText GetMessage() const;

private:

	TWeakPtr<FSequenceValidationResult> WeakItem;
};

void SSequenceValidatorResultEntry::Construct(const FArguments& InArgs)
{
	WeakItem = InArgs._Item;

	ChildSlot
	.Padding(0, 3, 5, 0)
	.VAlign(VAlign_Center)
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
			.Image(this, &SSequenceValidatorResultEntry::GetIcon)
			.ColorAndOpacity(FSlateColor::UseForeground())
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2, 0)
		[
			SNew(STextBlock)
			.Text(this, &SSequenceValidatorResultEntry::GetMessage)
		]
	];
}

const FSlateBrush* SSequenceValidatorResultEntry::GetIcon() const
{
	if (TSharedPtr<FSequenceValidationResult> Item = WeakItem.Pin())
	{
		if (UObject* Target = Item->GetTarget())
		{
			TSharedRef<FSequenceValidatorStyle> ValidatorStyle = FSequenceValidatorStyle::Get();

			if (Target->IsA<UMovieSceneSection>())
			{
				return ValidatorStyle->GetBrush("ValidationResult.Section");
			}
			else if (Target->IsA<UMovieSceneTrack>())
			{
				return ValidatorStyle->GetBrush("ValidationResult.Track");
			}
			else if (Target->IsA<UMovieSceneSequence>())
			{
				return ValidatorStyle->GetBrush("ValidationResult.Sequence");
			}
		}
	}
	return nullptr;
}

FText SSequenceValidatorResultEntry::GetMessage() const
{
	if (TSharedPtr<FSequenceValidationResult> Item = WeakItem.Pin())
	{
		const FText& UserMessage = Item->GetUserMessage();
		if (!UserMessage.IsEmpty())
		{
			return UserMessage;
		}

		UObject* Target = Item->GetTarget();
		if (Target)
		{
			return FText::FromString(GetNameSafe(Target));
		}
	}
	return FText::GetEmpty();
}

void SSequenceValidatorResults::Construct(const FArguments& InArgs)
{
	Validator = InArgs._Validator;

	TSharedRef<FSequenceValidatorStyle> ValidatorStyle = FSequenceValidatorStyle::Get();

	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Margin(4.f)
			.Text(LOCTEXT("ResultsTitle", "Results"))
			.TextStyle(ValidatorStyle, "SequenceValidator.PanelTitleText")
		]
		+SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SOverlay)
			+SOverlay::Slot()
			[
				SNew(SBorder)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.Visibility(this, &SSequenceValidatorResults::GetEmptyResultsMessageVisibility)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("EmptyResultsMessage", "All good!"))
				]
			]
			+SOverlay::Slot()
			[
				SAssignNew(TreeView, STreeView<FTreeItemPtr>)
				.TreeItemsSource(&ItemSource)
				.OnGenerateRow(this, &SSequenceValidatorResults::OnTreeViewGenerateRow)
				.OnGetChildren(this, &SSequenceValidatorResults::OnTreeViewGetChildren)
				.OnMouseButtonDoubleClick(this, &SSequenceValidatorResults::OnTreeViewMouseButtonDoubleClick)
			]
		]
	];
}

TSharedRef<ITableRow> SSequenceValidatorResults::OnTreeViewGenerateRow(TSharedPtr<FSequenceValidationResult> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	TSharedRef<FSequenceValidatorStyle> ValidatorStyle = FSequenceValidatorStyle::Get();
	return SNew(STableRow<TSharedPtr<FSequenceValidationResult>>, OwnerTable)
			.Style(&ValidatorStyle->GetWidgetStyle<FTableRowStyle>("ValidationResult.RowStyle"))
			[
				SNew(SSequenceValidatorResultEntry)
					.Item(Item)
			];
}

void SSequenceValidatorResults::OnTreeViewGetChildren(FTreeItemPtr Item, TArray<FTreeItemPtr>& OutChildren)
{
	OutChildren.Append(Item->GetChildren());
}

void SSequenceValidatorResults::OnTreeViewMouseButtonDoubleClick(FTreeItemPtr Item)
{
	TSharedPtr<FSequenceValidationResult> RootItem = Item->GetRoot();
	if (!RootItem)
	{
		return;
	}

	UObject* Asset = RootItem->GetTarget();
	if (!Asset)
	{
		return;
	}
	
	// Open the root sequence for this result, and grab the Sequencer editor that should now be open.
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	{
		FScopedSlowTask SlowTask(1.f, LOCTEXT("OpenSequenceSlowTask", "Loading sequence..."));
		SlowTask.MakeDialog();
		SlowTask.EnterProgressFrame();

		AssetEditorSubsystem->OpenEditorForAsset(Asset);
	}

	TSharedPtr<ISequencer> Sequencer;
	if (Asset->IsA<ULevelSequence>())
	{
		ILevelSequenceEditorToolkit* SequencerEditor = (ILevelSequenceEditorToolkit*)AssetEditorSubsystem->FindEditorForAsset(Asset, true);
		if (SequencerEditor)
		{
			Sequencer = SequencerEditor->GetSequencer();
		}
	}

	if (!ensureMsgf(Sequencer, TEXT("Couldn't open Sequencer editor for root sequence '%s'"), *GetNameSafe(Asset)))
	{
		return;
	}

	UObject* Target = Item->GetTarget();
	if (Target)
	{
		// Focus the sub-sequence for the target (it might be a sub-sequence, or the currently open Sequencer
		// may be focused on something else).
		Sequencer->PopToSequenceInstance(MovieSceneSequenceID::Root);
		TArray<UMovieSceneSubSection*> SubSectionTrail;
		Item->GetSubSectionTrail(SubSectionTrail);
		for (UMovieSceneSubSection* SubSection : SubSectionTrail)
		{
			Sequencer->FocusSequenceInstance(*SubSection);
		}

		// Select the track/section/etc that relates to the message.
		if (UMovieSceneTrack* TargetTrack = Cast<UMovieSceneTrack>(Target))
		{
			Sequencer->SelectTrack(TargetTrack);
		}
		else if (UMovieSceneSection* TargetSection = Cast<UMovieSceneSection>(Target))
		{
			Sequencer->SelectSection(TargetSection);
		}

		// Move the time head to a time that relates to the message.
		if (Item->HasLocalTime())
		{
			Sequencer->SetLocalTime(Item->GetLocalTime());
		}
	}
}

EVisibility SSequenceValidatorResults::GetEmptyResultsMessageVisibility() const
{
	return ItemSource.IsEmpty() ? EVisibility::Visible : EVisibility::Hidden;
}

void SSequenceValidatorResults::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (bUpdateItemSource)
	{
		bUpdateItemSource = false;

		UpdateItemSource();

		TreeView->RequestTreeRefresh();

		for (FTreeItemPtr Item : ItemSource)
		{
			TreeView->SetItemExpansion(Item, true);
		}
	}
}

void SSequenceValidatorResults::RequestListRefresh()
{
	bUpdateItemSource = true;
}

void SSequenceValidatorResults::UpdateItemSource()
{
	ItemSource.Reset();

	const FSequenceValidationResults& Results = Validator->GetResults();
	for (TSharedPtr<FSequenceValidationResult> Result : Results.GetResults())
	{
		ItemSource.Add(Result);
	}
}

}  // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE

