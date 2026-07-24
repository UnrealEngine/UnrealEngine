// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimePosing/Sequencer/TimePosingSequencerExtension.h"

#include "CurveEditor.h"
#include "ISequencer.h"
#include "MVVM/CurveEditorExtension.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "Misc/FrameRate.h"
#include "TimePosing/CurveEditor/CurveEditorTimePosingToolExtension.h"
#include "TimePosing/TimePosingData.h"
#include "TimePosing/TimePosingSettings.h"
#include "TimePosing/TimePosingTool.h"

namespace UE::AIE::TimePosing
{
	UE_SEQUENCER_DEFINE_VIEW_MODEL_TYPE_ID(FTimePosingSequencerExtension);

	FTimePosingSequencerExtension::FTimePosingSequencerExtension()
		: Tool(MakeShared<FTimePosingTool>())
	{
	}

	FTimePosingSequencerExtension::~FTimePosingSequencerExtension()
	{
		// Idempotent: harmless if Start was never called (still-active sessions get cleaned up here).
		ViewportInteractor.Stop();

		// Remove any still-bound time-changed callback so the Sequencer doesn't fire into a
		// freed member function during shutdown.
		if (TimeChangedHandle.IsValid())
		{
			if (const TSharedPtr<ISequencer> Sequencer = GetSequencer())
			{
				Sequencer->OnGlobalTimeChanged().Remove(TimeChangedHandle);
			}
			TimeChangedHandle.Reset();
		}
	}

	void FTimePosingSequencerExtension::OnCreated(TSharedRef<::UE::Sequencer::FViewModel> InOwner)
	{
		WeakOwnerModel = InOwner->CastThisShared<::UE::Sequencer::FSequencerEditorViewModel>();
	}

	TSharedPtr<ISequencer> FTimePosingSequencerExtension::GetSequencer() const
	{
		const TSharedPtr<::UE::Sequencer::FSequencerEditorViewModel> Owner = WeakOwnerModel.Pin();
		return Owner.IsValid() ? Owner->GetSequencer() : nullptr;
	}

	void FTimePosingSequencerExtension::SetActive(bool bNewActive, bool bDispatchToCurveEditor)
	{
		// Re-entrancy guard: idempotent when value doesn't change. This is what prevents
		// infinite loops between curve editor MakeToolActive and our OnToolActivated/Deactivated
		// (which also call back into SetActive).
		if (bIsActive == bNewActive)
		{
			return;
		}

		if (bNewActive)
		{
			SeedIfNeeded();
		}

		bIsActive = bNewActive;

		// Drive the viewport-gizmo interactor directly from SetActive - no separate OnActiveChanged
		// subscription needed. Start binds the CR gizmo delegates; Stop unbinds and drops the proxy.
		if (bNewActive)
		{
			ViewportInteractor.Start(this);

			// Listen for Sequencer time changes so we can slide the anchors when
			// UTimePosingSettings::bCenterOnCurrentFrame is enabled.
			if (const TSharedPtr<ISequencer> Sequencer = GetSequencer())
			{
				TimeChangedHandle = Sequencer->OnGlobalTimeChanged().AddRaw(this, &FTimePosingSequencerExtension::OnSequencerTimeChanged);

				// Catch up on time changes that happened while we were inactive: if the playhead
				// moved between the last toggle-off and now, the handler applies the accumulated
				// shift right here. On the very first activation Delta is zero (LastSequencerTime
				// was just set to the seed center) so this is a no-op.
				OnSequencerTimeChanged();
			}
		}
		else
		{
			ViewportInteractor.Stop();

			if (TimeChangedHandle.IsValid())
			{
				if (const TSharedPtr<ISequencer> Sequencer = GetSequencer())
				{
					Sequencer->OnGlobalTimeChanged().Remove(TimeChangedHandle);
				}
				TimeChangedHandle.Reset();
			}
		}

		if (bDispatchToCurveEditor)
		{
			DispatchToCurveEditor(bNewActive);
		}

		ActiveChangedDelegate.Broadcast(bIsActive);
	}

	void FTimePosingSequencerExtension::DispatchToCurveEditor(bool bShouldBeActive)
	{
		const TSharedPtr<::UE::Sequencer::FSequencerEditorViewModel> Owner = WeakOwnerModel.Pin();
		if (!Owner)
		{
			return;
		}

		const ::UE::Sequencer::FCurveEditorExtension* CurveExt =
			Owner->CastDynamic<::UE::Sequencer::FCurveEditorExtension>();
		if (!CurveExt)
		{
			return;
		}

		const TSharedPtr<FCurveEditor> CurveEditor = CurveExt->GetCurveEditor();
		if (!CurveEditor)
		{
			return;
		}

		FCurveEditorTimePosingToolExtension* Adapter = FCurveEditorTimePosingToolExtension::FindForCurveEditor(*CurveEditor);
		if (!Adapter)
		{
			return;
		}

		const FCurveEditorToolID AdapterID = Adapter->GetToolID();
		const bool bIsCurrentlyActive = CurveEditor->IsToolActive(AdapterID);

		if (bShouldBeActive && !bIsCurrentlyActive)
		{
			CurveEditor->MakeToolActive(AdapterID);
		}
		else if (!bShouldBeActive && bIsCurrentlyActive)
		{
			CurveEditor->MakeToolActive(FCurveEditorToolID::Unset());
		}
	}

	void FTimePosingSequencerExtension::SeedIfNeeded()
	{
		if (bHasBeenSeeded)
		{
			return;
		}

		const TSharedPtr<ISequencer> Sequencer = GetSequencer();
		if (!Sequencer.IsValid())
		{
			return;
		}

		const FFrameNumber Center = Sequencer->GetLocalTime().Time.GetFrame();
		Tool->Initialize(Center, Sequencer->GetFocusedTickResolution(), Sequencer->GetFocusedDisplayRate());
		LastSequencerTime = Center;
		bHasBeenSeeded = true;
	}

	void FTimePosingSequencerExtension::SeedFromKeyRange(FFrameNumber InMin, FFrameNumber InMax)
	{
		const TSharedPtr<ISequencer> Sequencer = GetSequencer();
		if (!Sequencer.IsValid())
		{
			return;
		}

		// Reuse FTimePosingTool::Initialize to lazy-create the UTimePosingData and push the current
		// display rate onto it. On the very first seed this also lays out the anchors from the
		// settings widths so we can read back default offsets below. Subsequent seeds find Data
		// already valid and skip the SeedAroundCenter step.
		const FFrameNumber Center = Sequencer->GetLocalTime().Time.GetFrame();
		Tool->Initialize(Center, Sequencer->GetFocusedTickResolution(), Sequencer->GetFocusedDisplayRate());

		UTimePosingData* Data = Tool->GetData();
		if (!Data)
		{
			return;
		}

		if (const UTimePosingSettings* Settings = GetDefault<UTimePosingSettings>())
		{
			if (Settings->bCenterOnCurrentFrame)
			{
				return;
			}
		}
		const int32 TicksPerFrame = FMath::Max(Data->GetTicksPerDisplayFrame(), 1);

		// Snap the selection bounds to display frames. The middles are allowed to collapse onto
		// the same frame, so a single-key selection (or coincident min/max after snapping) just
		// gives MiddleLeft == MiddleRight at that frame; only the ordering invariant is enforced.
		const int32 SnappedMin = Data->SnapToDisplayFrame(InMin).Value;
		const int32 SnappedMax = FMath::Max(Data->SnapToDisplayFrame(InMax).Value, SnappedMin);

		// Compute the offsets from the live anchor positions. On first activation Initialize just
		// laid them out from the settings widths, so this reads back the settings defaults. On
		// subsequent activations this reads back whatever the user has dragged to - which is the
		// requested "keep the offset differences from the middle to each of the fars to be the
		// same as it was before" behaviour. Both offsets are floor-clamped to one display frame
		// so far/middle never collapse onto each other.
		const int32 LeftOffset  = FMath::Max(Data->MiddleLeft.Value  - Data->FarLeft.Value,     TicksPerFrame);
		const int32 RightOffset = FMath::Max(Data->FarRight.Value    - Data->MiddleRight.Value, TicksPerFrame);

		Data->MiddleLeft  = FFrameNumber(SnappedMin);
		Data->MiddleRight = FFrameNumber(SnappedMax);
		Data->FarLeft     = FFrameNumber(SnappedMin - LeftOffset);
		Data->FarRight    = FFrameNumber(SnappedMax + RightOffset);

		// Rebase the follow-mode reference so SetActive's explicit OnSequencerTimeChanged sees
		// Delta = 0 and doesn't immediately shift the just-seeded layout away from the selection.
		LastSequencerTime = Center;
		bHasBeenSeeded = true;
	}

	void FTimePosingSequencerExtension::OnSequencerTimeChanged()
	{
		UTimePosingData* Data = Tool->GetData();
		const TSharedPtr<ISequencer> Sequencer = GetSequencer();
		if (!Data || !Sequencer.IsValid())
		{
			return;
		}

		const FFrameNumber NewTime = Sequencer->GetLocalTime().Time.GetFrame();

		// Snap both endpoints to display frames before computing the shift. The playhead can land
		// on an arbitrary tick (sub-frame scrub, drag-while-paused, etc.), so subtracting snapped
		// values keeps the shift on a display-frame boundary even when neither raw endpoint is.
		// LastSequencerTime stores the raw playhead - update it unsnapped so a future snapped
		// comparison still measures absolute distance from the original sample.
		const FFrameNumber SnappedNew = Data->SnapToDisplayFrame(NewTime);
		const FFrameNumber SnappedOld = Data->SnapToDisplayFrame(LastSequencerTime);
		LastSequencerTime = NewTime;

		const int32 Delta = SnappedNew.Value - SnappedOld.Value;
		if (Delta == 0)
		{
			return;
		}

		const UTimePosingSettings* Settings = GetDefault<UTimePosingSettings>();
		if (!Settings || !Settings->bCenterOnCurrentFrame)
		{
			return;
		}

		// Shift all four anchors by the playhead delta. This preserves each anchor's offset from
		// the local time exactly (including user-adjusted asymmetric layouts). Direct field
		// assignment - no MoveAnchor (which would clamp to neighbors and compress the layout
		// near timeline edges), no Modify() (auto-follow is not a user edit, not undoable).
		Data->FarLeft     = FFrameNumber(Data->FarLeft.Value     + Delta);
		Data->MiddleLeft  = FFrameNumber(Data->MiddleLeft.Value  + Delta);
		Data->MiddleRight = FFrameNumber(Data->MiddleRight.Value + Delta);
		Data->FarRight    = FFrameNumber(Data->FarRight.Value    + Delta);
	}
}
