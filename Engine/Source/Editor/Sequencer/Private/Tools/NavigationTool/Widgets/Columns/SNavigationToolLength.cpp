// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolLength.h"
#include "ISequencer.h"
#include "Sections/MovieSceneSubSection.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "Widgets/Input/SEditableTextBox.h"

#define LOCTEXT_NAMESPACE "SNavigationToolLength"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolLength::Construct(const FArguments& InArgs
	, const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InView
	, const TSharedRef<SNavigationToolTreeRow>& InRowWidget)
{
	WeakItem = InItem;
	WeakView = InView;
	WeakRowWidget = InRowWidget;

	auto EmptyContent = [this]()
	{
		ChildSlot
		[
			SNullWidget::NullWidget
		];
	};

	if (!WeakItem.IsValid() || !WeakView.IsValid())
	{
		EmptyContent();
		return;
	}

	const FNavigationToolSequence* const SequenceItem = WeakItem.Pin()->CastTo<FNavigationToolSequence>();
	if (!SequenceItem || !IsValid(SequenceItem->GetSubSection()))
	{
		EmptyContent();
		return;
	}

	ChildSlot
		[
			SNew(SEditableTextBox)
			.Style(FAppStyle::Get(), TEXT("Sequencer.NavigationTool.NonEditableTextBox"))
			.Justification(ETextJustify::Center)
			.IsReadOnly(true)
			.Text_Lambda([this]()
				{
					return FText::FromString(FString::FromInt(GetLengthValue()));
				})
		];
}

int32 SNavigationToolLength::GetLengthValue() const
{
	const TSharedPtr<INavigationToolView> ToolView = WeakView.Pin();
	if (!ToolView.IsValid())
	{
		return 0;
	}

	const TSharedPtr<ISequencer> Sequencer = ToolView->GetSequencer();
	if (!Sequencer.IsValid())
	{
		return 0;
	}

	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (!IsValid(SubSection))
	{
		return 0;
	}

	const FFrameNumber FrameLength = SubSection->GetRange().Size<FFrameNumber>();
	const FFrameNumber ConvertedFrameLength = ConvertFrameTime(FrameLength
		, Sequencer->GetFocusedTickResolution()
		, Sequencer->GetFocusedDisplayRate()).FrameNumber;

	return ConvertedFrameLength.Value;
}

}

#undef LOCTEXT_NAMESPACE
