// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/KeyHelperUtils.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"
#include "MVVM/Selection/Selection.h"
#include "Sequencer.h"
#include "SequencerSelectedKey.h"
#include "ToolableTimeline/DragOperations/KeyDragOperation.h"
#include "ToolableTimeline/DragOperations/ToolableTimelineMarkDragOperation.h"
#include "ToolableTimeline/MouseInputData.h"
#include "ToolableTimeline/ToolableTimeline.h"

namespace UE::Sequencer::ToolableTimeline
{

template <typename TKeyCacheType>
class FToolableTimelineKeyAndMarkDragOperation
{
public:
	FToolableTimelineKeyAndMarkDragOperation(const FMouseInputData& InMouseInput
		, const TSet<FSequencerSelectedKey>& InKeys, const TSet<int32>& InMarkedFrames, const TRange<double>& InViewRange)
	{
		DragSource = EDragSource::Key;
		WeakTimeline = InMouseInput.Timeline;

		KeyDragOperation.Emplace(InMouseInput, InKeys, InViewRange);
		MarkDragOperation.Emplace(InMouseInput, InViewRange, InMarkedFrames);
	}

	FToolableTimelineKeyAndMarkDragOperation(const FMouseInputData& InMouseInput
		, const TRange<double>& InViewRange, const int32 InHitMarkIndex, const bool bInIncludeSelectedSections)
	{
		DragSource = EDragSource::Mark;
		WeakTimeline = InMouseInput.Timeline;

		if (bInIncludeSelectedSections)
		{
			CacheSelectedSections(InMouseInput);
		}

		TSet<FSequencerSelectedKey> SelectedKeys = GetSelectedKeys(InMouseInput);

		// A moving section already carries its keys, so drop those keys from the key drag
		// or they would move twice per drag update. Keys in locked or read-only sections are
		// dropped too, matching the full view, so the drag cannot move keys whose section cannot move.
		for (TSet<FSequencerSelectedKey>::TIterator It = SelectedKeys.CreateIterator(); It; ++It)
		{
			UMovieSceneSection* const Section = It->Section;
			// IsReadOnly also reports locked sections
			if (Section && (Section->IsReadOnly() || CachedSections.Contains(Section)))
			{
				It.RemoveCurrent();
			}
		}

		if (!SelectedKeys.IsEmpty())
		{
			KeyDragOperation.Emplace(InMouseInput, SelectedKeys, InViewRange);
		}

		MarkDragOperation.Emplace(InMouseInput, InViewRange, InHitMarkIndex);
	}

	void UpdateDrag(const FMouseInputData& InMouseInput)
	{
		if (DragSource == EDragSource::Mark && MarkDragOperation.IsSet())
		{
			MarkDragOperation->UpdateDrag(InMouseInput);
		}
		else if (DragSource == EDragSource::Key && KeyDragOperation.IsSet())
		{
			KeyDragOperation->UpdateDrag(InMouseInput);
		}
	}

	void UpdateMarkDragAndKeys(const FMouseInputData& InMouseInput)
	{
		if (!MarkDragOperation.IsSet())
		{
			return;
		}

		MarkDragOperation->UpdateDrag(InMouseInput);

		const FFrameTime TotalKeyDelta = MarkDragOperation->GetTotalDraggedMarkDelta();

		// Skip the key-cache rebuild/apply when the delta is unchanged since we last applied it, mirroring the
		// LastAppliedSectionDelta guard in ApplySectionDelta. Unset counts as zero so a drag that has not
		// produced a delta yet skips the pointless zero-delta apply.
		if (KeyDragOperation.IsSet()
			&& LastAppliedKeyDelta.Get(FFrameTime(0)) != TotalKeyDelta)
		{
			LastAppliedKeyDelta = TotalKeyDelta;

			FMultiChannelKeyCache<TKeyCacheType>& ChannelCache = KeyDragOperation->GetChannelCache();
			// The mark drag already snapped TotalKeyDelta, so keys ride it uniformly and keep their
			// sub-frame offsets, matching the full view's whole-frame key transform
			ChannelCache.RecomputeForDrag(InMouseInput.Timeline, TotalKeyDelta, /*bInSnapKeys=*/false);
			ChannelCache.ApplyKeyTimes(InMouseInput.Timeline, /*bInNotifyMovieSceneDataChanged=*/false);
		}

		ApplySectionDelta(InMouseInput.Timeline, TotalKeyDelta, EPropertyChangeType::Interactive);
	}

	void UpdateMarkedFramesFromKeyDrag(const TSharedRef<FToolableTimeline>& InTimeline, const FFrameTime& InTotalDeltaTime)
	{
		if (MarkDragOperation.IsSet())
		{
			MarkDragOperation->ApplyDelta(InTimeline, InTotalDeltaTime);
		}
	}

	void RestoreInitialKeyAndMarkTimes(const TSharedRef<FToolableTimeline>& InTimeline)
	{
		if (KeyDragOperation.IsSet())
		{
			KeyDragOperation->RestoreInitialKeyTimes();
		}

		if (MarkDragOperation.IsSet())
		{
			// Restore the exact initial times. ApplyDelta would run them through SnapTime, mutating
			// off-grid marks on a cancelled drag.
			MarkDragOperation->RestoreInitialMarkTimes(InTimeline);
		}
		ApplySectionDelta(InTimeline, FFrameTime(0), EPropertyChangeType::Interactive);

		// Keys were restored outside the cache-apply path, so forget the last applied delta. The next
		// drag update re-applies whenever its delta differs from zero (an unset delta counts as zero).
		LastAppliedKeyDelta.Reset();

		// Sections are back at their initial state, so clear their delta too. Leaving it set would make
		// FinalizeSectionDrag run its end-of-drag pass and mutate tracks for a cancelled drag.
		LastAppliedSectionDelta.Reset();
	}

	/** Returns true when the sort reordered marks, so the caller can rebuild after its transaction closes */
	bool SortMarkedFrames(const TSharedRef<FToolableTimeline>& InTimeline)
	{
		if (!MarkDragOperation.IsSet())
		{
			return false;
		}

		const bool bMarksReordered = MarkDragOperation->SortMarkedFrames(InTimeline);
		FinalizeSectionDrag(InTimeline);
		return bMarksReordered;
	}

	void FinalizeDrag(const TSharedRef<FToolableTimeline>& InTimeline)
	{
		// Marked frames are deliberately NOT sorted here, unlike SortMarkedFrames above. Callers whose
		// drag ends through OnMarkEndDrag get their sort from FSequencer::OnMarkEndDrag, which sorts via
		// SortMarkedFramesAndRemapSelection and remaps the mark selection to the new order. Sorting
		// first would make that remap an identity map and strand the selection on stale indices.
		FinalizeSectionDrag(InTimeline);
	}

	void ResetDrag()
	{
		if (KeyDragOperation.IsSet())
		{
			KeyDragOperation->ResetDrag();
		}
		if (MarkDragOperation.IsSet())
		{
			MarkDragOperation->ResetDrag();
		}

		// Finalize rather than discard the section drag state. The finalize early-outs when there is
		// nothing to apply, and a drag that still has moved sections gets its final ValueSet
		// OnSectionMoved and FixRowIndices pass instead of silently dropping it.
		if (const TSharedPtr<FToolableTimeline> Timeline = WeakTimeline.Pin())
		{
			FinalizeSectionDrag(Timeline.ToSharedRef());
		}
		else
		{
			ResetSectionDragState();
		}
	}

	bool HasDragOp() const
	{
		const FToolableTimelineDragOperation* const DragOperation = GetDragOperation();
		return DragOperation ? DragOperation->HasDragOp() : false;
	}

	bool IsDragging() const
	{
		const FToolableTimelineDragOperation* const DragOperation = GetDragOperation();
		return DragOperation ? DragOperation->IsDragging() : false;
	}

	bool HasCachedKeys() const
	{
		return KeyDragOperation.IsSet() && KeyDragOperation->HasCachedKeys();
	}

	FVector2d GetAccumulatedLocalDelta() const
	{
		const FToolableTimelineDragOperation* const DragOperation = GetDragOperation();
		return DragOperation ? DragOperation->GetAccumulatedLocalDelta() : FVector2d::ZeroVector;
	}

	FFrameTime DragPixelsToTickFrameTime(const FMouseInputData& InMouseInput) const
	{
		const FToolableTimelineDragOperation* const DragOperation = GetDragOperation();
		return DragOperation ? DragOperation->DragPixelsToTickFrameTime(InMouseInput) : FFrameTime(0);
	}

	TRange<FFrameTime> GetInitialDisplayFrameTickRange() const
	{
		const FToolableTimelineDragOperation* const DragOperation = GetDragOperation();
		return DragOperation ? DragOperation->GetInitialDisplayFrameTickRange() : TRange<FFrameTime>();
	}

	FFrameTime ComputeDraggedTickTime(const FFrameRate& InTickResolution
		, const FFrameRate& InDisplayRate, const bool bInSnapToDisplayFrame) const
	{
		const FToolableTimelineDragOperation* const DragOperation = GetDragOperation();
		return DragOperation
			? DragOperation->ComputeDraggedTickTime(InTickResolution, InDisplayRate, bInSnapToDisplayFrame)
			: FFrameTime(0);
	}

	FMultiChannelKeyCache<TKeyCacheType>& GetChannelCache()
	{
		check(KeyDragOperation.IsSet());
		return KeyDragOperation->GetChannelCache();
	}

private:
	enum class EDragSource : uint8
	{
		Key,
		Mark
	};

	static TSet<FSequencerSelectedKey> GetSelectedKeys(const FMouseInputData& InMouseInput)
	{
		TSet<FSequencerSelectedKey> SelectedKeys = InMouseInput.Timeline->GetKeySelection().GetSelectedKeys();

		if (const TSharedPtr<FSequencer> Sequencer = InMouseInput.Timeline->GetSequencer())
		{
			FSequencerSelectedKey::AppendKeySelection(SelectedKeys, Sequencer->GetSelection().KeySelection);
		}

		return SelectedKeys;
	}

	void CacheSelectedSections(const FMouseInputData& InMouseInput)
	{
		const TSharedPtr<FSequencer> Sequencer = InMouseInput.Timeline->GetSequencer();
		if (!Sequencer.IsValid())
		{
			return;
		}

		// Sections grouped with a selected section move with it, matching the same drag in the full
		// Sequencer view, which expands its selection through the same helper
		const TSet<UMovieSceneSection*> SectionsToCache = KeyHelperUtils::GetMovableSectionSet(Sequencer->GetSelection().GetSelectedSections());

		for (UMovieSceneSection* const Section : SectionsToCache)
		{
			CachedSections.Add(Section);
		}
	}

	// Routes every cached section through its outer track. InMutateSection runs per section before its
	// track is notified. The final pass also transacts the tracks and repairs row indices.
	void NotifySectionsMoved(const EPropertyChangeType::Type InChangeType, const bool bInFinal
		, const TFunction<void(UMovieSceneSection&)>& InMutateSection = nullptr)
	{
		TSet<UMovieSceneTrack*> ChangedTracks;
		for (const TWeakObjectPtr<UMovieSceneSection>& WeakSection : CachedSections)
		{
			UMovieSceneSection* const Section = WeakSection.Get();
			if (!Section)
			{
				continue;
			}

			if (InMutateSection)
			{
				InMutateSection(*Section);
			}

			if (UMovieSceneTrack* const Track = Section->GetTypedOuter<UMovieSceneTrack>())
			{
				if (bInFinal)
				{
					Track->Modify();
				}
				Track->OnSectionMoved(*Section, InChangeType);
				ChangedTracks.Add(Track);
			}
		}

		for (UMovieSceneTrack* const Track : ChangedTracks)
		{
			if (bInFinal)
			{
				Track->FixRowIndices();
			}
			Track->UpdateEasing();
		}
	}

	void ApplySectionDelta(const TSharedRef<FToolableTimeline>& InTimeline
		, const FFrameTime& InTotalDeltaTime
		, const EPropertyChangeType::Type InChangeType)
	{
		if (CachedSections.IsEmpty())
		{
			return;
		}

		const FFrameNumber SectionDelta = InTotalDeltaTime.RoundToFrame();
		// MoveSection applies incremental deltas, so move by the difference from the last applied total
		const FFrameNumber IncrementalDelta = SectionDelta - LastAppliedSectionDelta.Get(FFrameNumber(0));
		if (IncrementalDelta == 0)
		{
			return;
		}

		// The first actual movement snapshots the sections. Deferred out of the constructor so a press
		// that never moves records nothing and its transaction is discarded as empty.
		if (!LastAppliedSectionDelta.IsSet())
		{
			for (const TWeakObjectPtr<UMovieSceneSection>& WeakSection : CachedSections)
			{
				if (UMovieSceneSection* const Section = WeakSection.Get())
				{
					Section->SetFlags(RF_Transactional);
					Section->Modify();

					if (UMovieSceneTrack* const Track = Section->GetTypedOuter<UMovieSceneTrack>())
					{
						Track->Modify();
					}
				}
			}
		}

		LastAppliedSectionDelta = SectionDelta;

		NotifySectionsMoved(InChangeType, /*bInFinal=*/false, [IncrementalDelta](UMovieSceneSection& InSection)
			{
				// MoveSection, unlike SetRange, carries the section's keys with it. Grouped sections pulled
				// into the drag can have keys that are not part of the key drag selection.
				InSection.MoveSection(IncrementalDelta);
			});

		if (const TSharedPtr<FSequencer> Sequencer = InTimeline->GetSequencer())
		{
			Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
		}
	}

	void ResetSectionDragState()
	{
		CachedSections.Empty();
		LastAppliedSectionDelta.Reset();
		LastAppliedKeyDelta.Reset();
	}

	void FinalizeSectionDrag(const TSharedRef<FToolableTimeline>& InTimeline)
	{
		if (CachedSections.IsEmpty() || !LastAppliedSectionDelta.IsSet())
		{
			ResetSectionDragState();
			return;
		}

		NotifySectionsMoved(EPropertyChangeType::ValueSet, /*bInFinal=*/true);

		ResetSectionDragState();
	}

	const FToolableTimelineDragOperation* GetDragOperation() const
	{
		if (DragSource == EDragSource::Mark && MarkDragOperation.IsSet())
		{
			return &MarkDragOperation.GetValue();
		}
		if (DragSource == EDragSource::Key && KeyDragOperation.IsSet())
		{
			return &KeyDragOperation.GetValue();
		}
		return nullptr;
	}

	EDragSource DragSource = EDragSource::Key;

	TOptional<FKeyDragOperation<TKeyCacheType>> KeyDragOperation;
	TOptional<FToolableTimelineMarkDragOperation> MarkDragOperation;

	TSet<TWeakObjectPtr<UMovieSceneSection>> CachedSections;

	/** The timeline this drag operates on, cached at construction so ResetDrag can finalize the section drag */
	TWeakPtr<FToolableTimeline> WeakTimeline;
	TOptional<FFrameNumber> LastAppliedSectionDelta;
	TOptional<FFrameTime> LastAppliedKeyDelta;
};

} // namespace UE::Sequencer::ToolableTimeline
