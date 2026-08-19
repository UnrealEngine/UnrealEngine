// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "MVVM/Extensions/DynamicExtensionContainer.h"
#include "MVVM/ViewModels/ViewModel.h"
#include "Templates/SharedPointer.h"
#include "TimePosing/Viewport/TimePosingViewportInteractor.h"

class FCurveEditor;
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
		 * Flip the active state. A call that actually turns the tool on re-seeds the anchors through
		 * ApplyActivationSeed; a call matching the current state returns early and does NOT re-seed,
		 * so this is not a way to re-frame an already-active tool. Broadcasts OnActiveChanged on any
		 * actual change and propagates the new state to the Sequencer's open curve editor (if any).
		 *
		 * Idempotent: setting to the current value is a no-op (this is the re-entrancy guard).
		 *
		 * @param bDispatchToCurveEditor   When false, the call only updates state + broadcasts -
		 *     used by FCurveEditorTimePosingToolExtension's OnToolActivated/Deactivated to keep
		 *     extension state in sync without recursing back into curve editor MakeToolActive.
		 */
		void SetActive(bool bNewActive, bool bDispatchToCurveEditor = true);

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnActiveChanged, bool /*bIsActive*/);
		FOnActiveChanged& OnActiveChanged() { return ActiveChangedDelegate; }

	private:
		/**
		 * Decide where the four anchors sit for this activation. The single seeding decision point -
		 * every entry path (toggle, hotkey, curve editor tool list) reaches it through SetActive.
		 *
		 * With UTimePosingSettings::bCenterOnCurrentFrame on, the band is always re-centred on the
		 * playhead keeping the widths it had, ignoring both the key selection and where it used to
		 * sit. With it off, the middle band is framed on the selected keys - the curve editor's
		 * selection first, then the Sequencer's - and with nothing selected the previous centre and
		 * widths are left alone. Either mode falls back to the UTimePosingSettings widths around the
		 * playhead the first time the tool is opened for this Sequencer.
		 */
		void ApplyActivationSeed();

		/** @return the key range to frame, curve editor selection first, then Sequencer's. Unset if neither has keys selected. */
		TOptional<TPair<FFrameNumber, FFrameNumber>> ResolveSelectionKeyRange() const;

		/**
		 * Move the two middle anchors onto [InMin, InMax] (snapped to display frames), preserving the
		 * live FarLeft<->MiddleLeft and MiddleRight<->FarRight offsets. Those offsets read back the
		 * settings widths on a first seed and whatever the user dragged to afterwards.
		 */
		void ApplyKeyRange(FFrameNumber InMin, FFrameNumber InMax);

		/**
		 * Centre the band on InCenter keeping its current centre width and its two falloff offsets,
		 * so an asymmetric layout stays asymmetric. Used by the bCenterOnCurrentFrame path, where the
		 * playhead - not the previous position - defines the centre.
		 */
		void RecenterOnCurrentFrame(FFrameNumber InCenter);

		/**
		 * @return the curve editor owned by this Sequencer, or null if it has none.
		 *
		 * Non-null does not mean visible - the FCurveEditor is created with the Sequencer widget and
		 * survives the tab closing. Use IsCurveEditorOpen when the answer should track the panel.
		 */
		TSharedPtr<FCurveEditor> GetCurveEditor() const;

		/** @return true while this Sequencer's curve editor panel is actually open. */
		bool IsCurveEditorOpen() const;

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
		 * seeded). Used as the reference for the follow-shift while active: the delta from this to the
		 * current local time is the amount we shift each anchor by, which is what preserves the gaps
		 * between anchors and their offsets relative to the playhead.
		 *
		 * Only meaningful between activation and deactivation - ApplyActivationSeed rebases it to the
		 * current playhead on every activation, so it never carries a delta across an inactive period.
		 */
		FFrameNumber LastSequencerTime = FFrameNumber(0);

		FOnActiveChanged ActiveChangedDelegate;
	};
}
