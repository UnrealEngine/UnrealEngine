// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Input/Reply.h"
#include "SubsonicActionEventViewCustomization.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FDragDropEvent;
class SWidget;
class USoundWave;
struct FAssetData;
struct FGeometry;
struct FPointerEvent;

namespace UE::Subsonic::Editor::PlayActionCardModel
{
	enum class EKnob : uint8;
	struct FKnobSpec;
}

namespace UE::Subsonic::Editor
{
	enum class EWaveformLaneHandle : uint8;

	/**
	 * Body of the Play Source card: the wave's lane, or a slot taking a dropped or picked wave while there is no
	 * Sound, beside a knob per base parameter; empty for any other Sound, which has no card. Built over the action
	 * as it stood at construction, and rebuilt by the Structural refresh that follows setting the Sound; the lane
	 * and knobs read the parameters every frame.
	 */
	class SSubsonicPlayActionCard : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicPlayActionCard) { }
			SLATE_ARGUMENT(FActionEventViewContext, Context)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// Whether the drag carries exactly one asset, an exact USoundWave, and the context's action may take it
		// (see PlayActionCardModel::CanAcceptWave).
		static bool CanAcceptWaveDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context);

		// Sets the dragged wave as the Sound. False, writing nothing, when CanAcceptWaveDrop does not hold or
		// the wave fails to load.
		static bool DropWave(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context);

		// Sets the knob's field to ClampKnobValue(Spec, Value), kept within the window (ClampKnobToWindow), in one
		// Value edit. A bound field, or a value the field already holds, writes nothing.
		static void SetKnobValue(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobSpec& Spec, float Value);

		// Sets the action's Sound in one Structural edit; null clears it. A Sound other than a plain wave, or the
		// one it already holds, writes nothing.
		static void SetSound(const FActionEventViewContext& Context, USoundWave* Sound);

		// SWidget
		virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	private:
		TSharedRef<SWidget> BuildEmptySlot();
		TSharedRef<SWidget> BuildKnob(PlayActionCardModel::EKnob Knob);
		TSharedRef<SWidget> BuildKnobBank();
		TSharedRef<SWidget> BuildLane(const USoundWave& Wave);

		// Writes one step of a knob or lane drag, opening the drag's edit on its first change.
		void ApplyDragValue(const PlayActionCardModel::FKnobSpec& Spec, float Value);

		void OnKnobArcPositionChanged(const PlayActionCardModel::FKnobSpec& Spec, float ArcPosition);
		// The lane draws the peaks it was built with, so a reimport or edit of the wave rebuilds the row.
		void OnLaneDataInvalidated(const USoundWave& Wave);

		// Bound by shared pointer: the lane reports a drag's end from its own destructor, which runs after this
		// card's members are gone.
		void OnLaneHandleDragEnded();
		void OnLaneHandleDragged(EWaveformLaneHandle Handle, float Value);
		void OnSoundPicked(const FAssetData& Asset);

		FActionEventViewContext Context;

		// The time knobs' range: the Sound's duration as the card was built (see PlayActionCardModel::GetKnobTimeLimit).
		float KnobTimeLimitSeconds = 0.0f;

		// The open edit of a knob or lane drag, from its first change to its release, so the drag is one undo
		// entry. Destroying the card mid-drag closes it.
		TUniquePtr<FScopedActionEdit> PendingDragEdit;

		// Resolved on drag enter and cleared on leave or drop, so painting never resolves the action.
		bool bIsAcceptingWaveDrag = false;
	};

	// Header summary of a collapsed Play Source card: the wave's lane and name, or a hint when there is no wave
	// to show.
	class SSubsonicPlayActionCardSummary : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicPlayActionCardSummary) { }
			SLATE_ARGUMENT(FActionEventViewContext, Context)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
	};
} // namespace UE::Subsonic::Editor
