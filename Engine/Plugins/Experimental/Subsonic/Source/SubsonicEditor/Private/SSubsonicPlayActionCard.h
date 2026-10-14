// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Input/Reply.h"
#include "Misc/CoreMiscDefines.h"
#include "SubsonicActionEventViewCustomization.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FDragDropEvent;
class SWidget;
class UScriptStruct;
class USoundWave;
struct FAssetData;
struct FGeometry;
struct FPointerEvent;

namespace UE::Subsonic
{
	struct FSubsonicEventAction_GeneratorSourcePlay;
}

namespace UE::Subsonic::Editor::PlayActionCardModel
{
	enum class EKnob : uint8;
	struct FKnobSpec;
}

namespace UE::Subsonic::Editor
{
	enum class EWaveformLaneHandle : uint8;

	/**
	 * Body of the Play Source card, beside a knob per base parameter. In Sound mode, the wave's lane, or a slot taking
	 * a dropped or picked sound while there is none. In Selector mode, a row per wave that opens to show the wave's
	 * lane, one row at a time, above a slot adding more. Empty while the action has no card (see
	 * PlayActionCardModel::HasCard). Built over the action as it stood at construction, and rebuilt by the Structural
	 * refresh that follows a change of mode or sounds; the lanes and knobs read the parameters every frame.
	 */
	class SSubsonicPlayActionCard : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicPlayActionCard) { }
			SLATE_ARGUMENT(FActionEventViewContext, Context)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// Adds the plain waves among Waves that Sounds does not hold yet, in one Structural edit. A selector keeps its rule;
		// any other mode becomes a Random selector, as SetSoundMode would set it. Writes nothing for a selector when no
		// wave is new, nor for a Sound mode action whose Sound a binding drives.
		static void AddWaves(const FActionEventViewContext& Context, TConstArrayView<USoundWave*> Waves);

		// Whether the drag carries assets the context's action takes (see PlayActionCardModel::ResolveSoundDrop).
		static bool CanAcceptSoundDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context);

		// Sets or adds the dragged sounds as PlayActionCardModel::ResolveSoundDrop decides. False, writing nothing, when
		// it takes none of them or none loads.
		static bool DropSounds(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context);

		// Removes the entry at Index in Sounds in one Structural edit. The entry's binding goes with it, and each later
		// entry's binding moves down with its wave.
		static void RemoveWave(const FActionEventViewContext& Context, int32 Index);

		// Sets the knob's field to ClampKnobValue(Spec, Value), kept within the window (ClampKnobToWindow), in one
		// Value edit. A bound field, or a value the field already holds, writes nothing.
		static void SetKnobValue(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobSpec& Spec, float Value);

		// Sets Sound mode and the action's sound, as the only entry in Sounds, in one Structural edit, pruning the
		// parameter store as a Details edit of the sound does; null leaves that entry empty, so a binding on it keeps an
		// entry to drive. A sound other than a plain wave or a MetaSound, or the one a Sound mode action already holds,
		// writes nothing.
		static void SetSound(const FActionEventViewContext& Context, USoundWave* Sound);

		// Gives the action a new mode of ModeType, a concrete FGeneratorSourceSoundMode subtype such as a selection rule, in
		// one edit: Sounds is conformed to it (see FGeneratorSourcePlayContext::SetSoundMode), and the parameter store
		// pruned. One selection rule for another is a Value edit, unless conforming empties entries the card has rows for;
		// any other change is Structural. A mode of that type already set writes nothing, nor does a selector for a
		// Sound mode action whose Sound a binding drives, and an abstract one, with an ensure, nothing either.
		static void SetSoundMode(const FActionEventViewContext& Context, const UScriptStruct& ModeType);

		// SWidget
		virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	private:
		TSharedRef<SWidget> BuildEmptySlot(bool bIsSelector);
		TSharedRef<SWidget> BuildKnob(PlayActionCardModel::EKnob Knob);
		TSharedRef<SWidget> BuildKnobBank();
		TSharedRef<SWidget> BuildLane(const USoundWave& Wave);
		TSharedRef<SWidget> BuildSelector(const FSubsonicEventAction_GeneratorSourcePlay& Action);
		TSharedRef<SWidget> BuildSelectorRow(int32 Index, const USoundWave* Wave);

		// A full lane whose bars, fade ramps and level a drag edits, as the knobs would.
		TSharedRef<SWidget> MakeEditableLane(const USoundWave& Wave, float Height);

		// Writes one step of a knob or lane drag, opening the drag's edit on its first change.
		void ApplyDragValue(const PlayActionCardModel::FKnobSpec& Spec, float Value);

		void OnKnobArcPositionChanged(const PlayActionCardModel::FKnobSpec& Spec, float ArcPosition);
		// The lanes draw the peaks they were built with, so a reimport or edit of a wave they draw rebuilds the row.
		void OnLaneDataInvalidated(const USoundWave& Wave);

		// Bound by shared pointer: the lane reports a drag's end from its own destructor, which runs after this
		// card's members are gone.
		void OnLaneHandleDragEnded();
		void OnLaneHandleDragged(EWaveformLaneHandle Handle, float Value);
		void OnSoundPicked(const FAssetData& Asset);
		void OnWavePicked(const FAssetData& Asset);

		FActionEventViewContext Context;

		// The selector row showing its lane; INDEX_NONE while every row is closed.
		int32 ExpandedWaveIndex = INDEX_NONE;

		// The time knobs' range as the card was built (see PlayActionCardModel::GetKnobTimeLimit).
		float KnobTimeLimitSeconds = 0.0f;

		// The open edit of a knob or lane drag, from its first change to its release, so the drag is one undo
		// entry. Destroying the card mid-drag closes it.
		TUniquePtr<FScopedActionEdit> PendingDragEdit;

		// Resolved on drag enter and cleared on leave or drop, so painting never resolves the action.
		bool bIsAcceptingSoundDrag = false;
	};

	// Header summary of a collapsed Play Source card: the first wave's lane and name, a count of any other waves, or
	// a hint when there is no wave to show.
	class SSubsonicPlayActionCardSummary : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicPlayActionCardSummary) { }
			SLATE_ARGUMENT(FActionEventViewContext, Context)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
	};
} // namespace UE::Subsonic::Editor
