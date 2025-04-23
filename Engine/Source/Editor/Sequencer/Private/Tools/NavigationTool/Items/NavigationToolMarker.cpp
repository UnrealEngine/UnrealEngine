// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolMarker.h"
#include "ISequencer.h"
#include "MovieScene.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneSubSection.h"
#include "Sequencer.h"
#include "SequencerSettings.h"
#include "Styling/StyleColors.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolScopedSelection.h"
#include "Tools/NavigationTool/NavigationToolStyle.h"
#include "Tools/NavigationTool/Utils/NavigationToolMiscUtils.h"

#define LOCTEXT_NAMESPACE "NavigationToolMarker"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolMarker::FNavigationToolMarker(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, const TSharedPtr<FNavigationToolSequence>& InParentSequenceItem
	, const int32 InMarkedFrameIndex)
	: Super(InTool, InParentItem)
	, WeakParentSequenceItem(InParentSequenceItem)
	, MarkedFrameIndex(InMarkedFrameIndex)
{
}

bool FNavigationToolMarker::IsItemValid() const
{
	return WeakParentSequenceItem.IsValid() && MarkedFrameIndex != INDEX_NONE;
}

bool FNavigationToolMarker::IsAllowedInTool() const
{
	return IsItemValid();
}

ENavigationToolItemViewMode FNavigationToolMarker::GetSupportedViewModes(const INavigationToolView& InToolView) const
{
	return ENavigationToolItemViewMode::ItemTree | ENavigationToolItemViewMode::HorizontalItemList;
}

FText FNavigationToolMarker::GetDisplayName() const
{
	if (const FMovieSceneMarkedFrame* const MarkedFrame = GetMarkedFrame())
	{
		return FText::FromString(MarkedFrame->Label);
	}
	return FText::GetEmpty();
}

FText FNavigationToolMarker::GetClassName() const
{
	return FMovieSceneMarkedFrame::StaticStruct()->GetDisplayNameText();
}

FSlateIcon FNavigationToolMarker::GetIcon() const
{
	return FSlateIcon(FNavigationToolStyle::Get().GetStyleSetName(), TEXT("Item.Marker.Icon"));
}

const FSlateBrush* FNavigationToolMarker::GetIconBrush() const
{
	return FNavigationToolStyle::Get().GetBrush(TEXT("Item.Marker.Icon"));
}

FSlateColor FNavigationToolMarker::GetIconColor() const
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return FStyleColors::Foreground;
	}

	USequencerSettings* const SequencerSettings = Sequencer->GetSequencerSettings();
	if (!IsValid(SequencerSettings))
	{
		return FStyleColors::Foreground;
	}

	return SequencerSettings->GetMarkedFrameColor();
}

FText FNavigationToolMarker::GetIconTooltipText() const
{
	if (const FMovieSceneMarkedFrame* const MarkedFrame = GetMarkedFrame())
	{
		return FText::FromString(MarkedFrame->Label);
	}
	return FText::GetEmpty();
}

bool FNavigationToolMarker::IsSelected(const FNavigationToolScopedSelection& InSelection) const
{
	return InSelection.IsSelected(GetParentSequence(), MarkedFrameIndex);
}

void FNavigationToolMarker::Select(FNavigationToolScopedSelection& InSelection) const
{
	InSelection.Select(GetParentSequence(), MarkedFrameIndex);
}

void FNavigationToolMarker::OnSelect()
{
	Super::OnSelect();
}

void FNavigationToolMarker::OnDoubleClick()
{
	UMovieSceneSequence* const Sequence = GetParentSequence();
	if (!IsValid(Sequence))
	{
		return;
	}

	const FMovieSceneMarkedFrame* const MarkedFrame = GetMarkedFrame();
	if (!MarkedFrame)
	{
		return;
	}

	FocusSequence(Tool, *Sequence, *MarkedFrame);
}

FNavigationToolItemId FNavigationToolMarker::CalculateItemId() const
{
	const TSharedPtr<FNavigationToolSequence> ParentSequenceItem = WeakParentSequenceItem.Pin();
	check(ParentSequenceItem.IsValid());

	FString MarkId = TEXT("Mark");
	FNavigationToolItemId::AddSeparatedSegment(MarkId, FString::FromInt(MarkedFrameIndex));

	return FNavigationToolItemId(GetParent()
		, ParentSequenceItem->GetSequence()
		, ParentSequenceItem->GetSubSection()
		, ParentSequenceItem->GetSubSectionIndex()
		, MarkId);
}

bool FNavigationToolMarker::CanDelete() const
{
	return IsItemValid();
}

bool FNavigationToolMarker::Delete()
{
	if (!IsItemValid())
	{
		return false;
	}

	UMovieScene* const MovieScene = GetParentMovieScene();
	if (!IsValid(MovieScene))
	{
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("NavigationToolDeleteMarker", "Delete Marker"));

	MovieScene->Modify();
	MovieScene->DeleteMarkedFrame(MarkedFrameIndex);

	return true;
}
	
bool FNavigationToolMarker::CanRename() const
{
	if (!IsItemValid())
	{
		return false;
	}

	const TSharedPtr<FNavigationToolSequence> ParentSequenceItem = WeakParentSequenceItem.Pin();
	if (!ParentSequenceItem.IsValid())
	{
		return false;
	}

	const UMovieScene* const MovieScene = ParentSequenceItem->GetSequenceMovieScene();
	if (!IsValid(MovieScene))
	{
		return false;
	}

	return MovieScene->CanModify();
}

bool FNavigationToolMarker::Rename(const FString& InName)
{
	if (!WeakParentSequenceItem.IsValid() || MarkedFrameIndex == INDEX_NONE)
	{
		return false;
	}

	UMovieScene* const MovieScene = WeakParentSequenceItem.Pin()->GetSequenceMovieScene();
	if (!IsValid(MovieScene))
	{
		return false;
	}

	const TArray<FMovieSceneMarkedFrame>& MarkedFrames = MovieScene->GetMarkedFrames();
	FMovieSceneMarkedFrame& MarkedFrame = const_cast<FMovieSceneMarkedFrame&>(MarkedFrames[MarkedFrameIndex]);

	bool bRenamed = false;

	if (!InName.Equals(MarkedFrame.Label, ESearchCase::CaseSensitive))
	{
		const FScopedTransaction Transaction(LOCTEXT("RenameTransaction", "Rename Marker"));

		MovieScene->Modify();
		MarkedFrame.Label = InName;

		bRenamed = true;
	}

	return bRenamed;
}

FFrameNumber FNavigationToolMarker::GetInTime() const
{
	if (!WeakParentSequenceItem.IsValid() || MarkedFrameIndex == INDEX_NONE)
	{
		return 0;
	}

	UMovieSceneSequence* const Sequence = WeakParentSequenceItem.Pin()->GetSequence();
	if (!IsValid(Sequence))
	{
		return 0;
	}

	UMovieScene* const MovieScene = Sequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return 0;
	}

	const TArray<FMovieSceneMarkedFrame>& MarkedFrames = MovieScene->GetMarkedFrames();
	FMovieSceneMarkedFrame& MarkedFrame = const_cast<FMovieSceneMarkedFrame&>(MarkedFrames[MarkedFrameIndex]);

	return MarkedFrame.FrameNumber;
}

void FNavigationToolMarker::SetInTime(const FFrameNumber& InTime)
{
	if (!WeakParentSequenceItem.IsValid() || MarkedFrameIndex == INDEX_NONE)
	{
		return;
	}

	UMovieSceneSequence* const Sequence = WeakParentSequenceItem.Pin()->GetSequence();
	if (!IsValid(Sequence))
	{
		return;
	}

	UMovieScene* const MovieScene = Sequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return;
	}

	const TArray<FMovieSceneMarkedFrame>& MarkedFrames = MovieScene->GetMarkedFrames();
	FMovieSceneMarkedFrame& MarkedFrame = const_cast<FMovieSceneMarkedFrame&>(MarkedFrames[MarkedFrameIndex]);

	if (InTime == MarkedFrame.FrameNumber)
	{
		return;
	}

	MovieScene->Modify();
	MarkedFrame.FrameNumber = InTime;

	if (const TSharedPtr<FSequencer> Sequencer = StaticCastSharedPtr<FSequencer>(GetOwnerTool().GetSequencer()))
	{
		Sequencer->InvalidateGlobalMarkedFramesCache();
	}
}

int32 FNavigationToolMarker::GetMarkedFrameIndex() const
{
	return MarkedFrameIndex;
}

FMovieSceneMarkedFrame* FNavigationToolMarker::GetMarkedFrame() const
{
	if (!IsItemValid())
	{
		return nullptr;
	}

	UMovieScene* const MovieScene = GetParentMovieScene();
	if (!IsValid(MovieScene))
	{
		return nullptr;
	}

	const TArray<FMovieSceneMarkedFrame>& MarkedFrames = MovieScene->GetMarkedFrames();
	if (!MarkedFrames.IsValidIndex(MarkedFrameIndex))
	{
		return nullptr;
	}

	return const_cast<FMovieSceneMarkedFrame*>(&MarkedFrames[MarkedFrameIndex]);
}

UMovieSceneSequence* FNavigationToolMarker::GetParentSequence() const
{
	if (const TSharedPtr<FNavigationToolSequence> ParentSequenceItem = WeakParentSequenceItem.Pin())
	{
		return ParentSequenceItem->GetSequence();
	}
	return nullptr;
}

UMovieScene* FNavigationToolMarker::GetParentMovieScene() const
{
	if (const TSharedPtr<FNavigationToolSequence> ParentSequenceItem = WeakParentSequenceItem.Pin())
	{
		return ParentSequenceItem->GetSequenceMovieScene();
	}
	return nullptr;
}

}

#undef LOCTEXT_NAMESPACE
