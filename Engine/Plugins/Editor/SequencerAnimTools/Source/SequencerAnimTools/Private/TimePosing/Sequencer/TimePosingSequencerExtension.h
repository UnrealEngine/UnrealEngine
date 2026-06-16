// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "MVVM/Extensions/DynamicExtensionContainer.h"
#include "MVVM/ViewModels/ViewModel.h"
#include "Templates/SharedPointer.h"
#include "TimePosing/Viewport/TimePosingViewportInteractor.h"

class ISequencer;

namespace UE::Sequencer
{
	class FSequencerEditorViewModel;
}

namespace UE::AIE::TimePosing
{
	class FTimePosingTool;

	/**
	 * Per-Sequencer dynamic extension that owns the Time Posing tool's data and active state.
	 *
	 * One instance is created per FSequencerEditorViewModel when the view model fires
	 * FSequencerEditorViewModel::OnRegisterDynamicExtensions during PreInitializeEditorImpl.
	 * All three view adapters (curve editor, Sequencer overlay, SimpleView tool) resolve
	 * this extension via the Sequencer's view model and share the same FTimePosingTool.
	 *
	 * SetActive() is the single mutator for the active flag. It broadcasts OnActiveChanged
	 * so all adapters react in lockstep. Re-entrancy is guarded by checking that the new
	 * value differs from the current value.
	 */
	class FTimePosingSequencerExtension : public ::UE::Sequencer::IDynamicExtension
	{
	public:
		UE_SEQUENCER_DECLARE_VIEW_MODEL_TYPE_ID(FTimePosingSequencerExtension)

		FTimePosingSequencerExtension();
		virtual ~FTimePosingSequencerExtension() override;

		//~ Begin IDynamicExtension
		virtual void OnCreated(TSharedRef<::UE::Sequencer::FViewModel> InOwner) override;
		//~ End IDynamicExtension

		/** @return the underlying tool (data + drag state). Always valid. */
		TSharedRef<FTimePosingTool> GetTool() const { return Tool; }

		/** @return the Sequencer this extension belongs to, or null if it has gone away. */
		TSharedPtr<ISequencer> GetSequencer() const;

		/** @return true if Time Posing is active on this Sequencer. */
		bool IsActive() const { return bIsActive; }

		/**
		 * Flip the active state. The first call with true seeds the tool's anchors from
		 * the Sequencer's playback range. Broadcasts OnActiveChanged on any actual change
		 * and propagates the new state to the Sequencer's open curve editor (if any).
		 *
		 * Idempotent: setting to the current value is a no-op (this is the re-entrancy guard).
		 *
		 * @param bDispatchToCurveEditor   When false, the call only updates state + broadcasts -
		 *     used by FCurveEditorTimePosingToolExtension's OnToolActivated/Deactivated to keep
		 *     extension state in sync without recursing back into curve editor MakeToolActive.
		 */
		void SetActive(bool bNewActive, bool bDispatchToCurveEditor = true);

		/**
		 * Anchor the two middle anchors to the supplied [InMin, InMax] frame range while preserving
		 * the existing FarLeft<->MiddleLeft and MiddleRight<->FarRight offsets. On the very first
		 * seed those offsets are taken from UTimePosingSettings::TimePoseFalloffWidth (converted to
		 * ticks via the focused Sequencer's tick resolution). Called from the curve editor adapter
		 * on activation so the tool snaps to whatever the user has selected.
		 *
		 * Updates bHasBeenSeeded and rebases LastSequencerTime to the current Sequencer time so
		 * the explicit follow-shift in SetActive doesn't drift the just-seeded layout.
		 */
		void SeedFromKeyRange(FFrameNumber InMin, FFrameNumber InMax);

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnActiveChanged, bool /*bIsActive*/);
		FOnActiveChanged& OnActiveChanged() { return ActiveChangedDelegate; }

	private:
		/**
		 * Seed the tool's four anchors around the Sequencer's current local time using widths from
		 * UTimePosingSettings. No-op after the first call - subsequent activations preserve user
		 * adjustments.
		 */
		void SeedIfNeeded();

		/** Propagate the new active state to the Sequencer's open curve editor (if any). */
		void DispatchToCurveEditor(bool bShouldBeActive);

		/**
		 * Bound to ISequencer::OnGlobalTimeChanged in SetActive(true), removed in SetActive(false).
		 * When UTimePosingSettings::bCenterOnCurrentFrame is true, shifts all four anchors by the
		 * delta between the previous range center and the new Sequencer local time, preserving
		 * the gaps between anchors. No-op when bCenterOnCurrentFrame is false.
		 */
		void OnSequencerTimeChanged();

		/** Cached pointer to the owning view model. Outlives us, but use weak ptr for safety. */
		TWeakPtr<::UE::Sequencer::FSequencerEditorViewModel> WeakOwnerModel;

		/** Tool owned by this extension. Created in the ctor. */
		TSharedRef<FTimePosingTool> Tool;

		/** Viewport-gizmo handler. Started on SetActive(true), stopped on SetActive(false) / destructor. */
		FTimePosingViewportInteractor ViewportInteractor;

		/** Single source of truth for "is Time Posing on for this Sequencer". */
		bool bIsActive = false;

		/** True after the first SetActive(true). */
		bool bHasBeenSeeded = false;

		/** Handle for the ISequencer::OnGlobalTimeChanged binding while active. */
		FDelegateHandle TimeChangedHandle;

		/**
		 * The Sequencer local time at the moment we last observed a change (or at the moment we
		 * seeded). Used as the reference for the follow-shift: the delta from this to the current
		 * local time is the amount we shift each anchor by, which is what preserves the gaps
		 * between anchors and their offsets relative to the playhead. Stays put while inactive so
		 * a re-activation can catch up on any time changes that happened while we weren't listening.
		 */
		FFrameNumber LastSequencerTime = FFrameNumber(0);

		FOnActiveChanged ActiveChangedDelegate;
	};
}
