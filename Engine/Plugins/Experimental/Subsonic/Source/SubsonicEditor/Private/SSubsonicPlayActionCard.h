// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Input/Reply.h"
#include "Misc/CoreMiscDefines.h"
#include "SubsonicActionEventViewCustomization.h"
#include "Templates/SharedPointer.h"
#include "Containers/Map.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/Layout/SBox.h"
#include "UObject/NameTypes.h"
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
	enum class ESubsonicPlaybackMode : uint8;
}

namespace UE::Subsonic::Editor::PlayActionCardModel
{
	enum class EKnob : uint8;
	struct FCardAction;
	struct FKnobSpec;
	struct FKnobTarget;
}

namespace UE::Subsonic::Editor
{
	enum class EWaveformLaneHandle : uint8;

	/**
	 * Body of the card of an action that plays from a sound container (see PlayActionCardModel::FCardAction): Play Source's,
	 * and Play Sound's. In Sound mode, the wave's lane, or a slot taking a dropped or picked sound while there
	 * is none, beside a knob for each playback value: the shared level, pitch and filters, and the one entry's window,
	 * fades and release. In Selector mode, a row per wave above a slot adding more, beside a square of knobs for the
	 * shared level, pitch and filters. A row opens, one at a time, to show the wave's lane beside a knob for each of its
	 * own values: its window, fades and release, and level, pitch and filters that stack on the shared ones.
	 *
	 * Each lane draws a box for its fade in, level and fade out, which drag as the knobs turn (see SWaveformLane). Every
	 * knob and box offers a binding button on hover, which opens the binding menu for its value (see
	 * BindingMenu::MakeMenu), drawn alike on both (see FWaveformLaneStyle::BindButtonBrush): grey, or blue while the value
	 * is bound, which keeps the button in view. A bound knob shows the parameter's default, which the binding copies into
	 * the value, and its tooltip names the parameter and whether the Event or the Collection defines it; a bound box reads
	 * the parameter's name.
	 *
	 * A value the action does not apply (see PlayActionCardModel::IsKnobApplied), as Play Sound's release, has no knob,
	 * and its lane bar or box neither drags nor binds.
	 *
	 * Empty while the action has no card (see PlayActionCardModel::HasCard). Built over the action as it stood at
	 * construction, and rebuilt by the Structural refresh that follows a change of mode or sounds; the lanes and knobs
	 * read the values every frame.
	 */
	class SSubsonicPlayActionCard : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicPlayActionCard) { }
			SLATE_ARGUMENT(FActionEventViewContext, Context)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// Adds the plain waves among Waves that the entries do not hold yet, in one Structural edit, each with its own
		// playback values. A selector keeps its rule; any other mode becomes a Random selector, as SetSoundMode would set
		// it. Writes nothing for a selector when no wave is new, nor for a Sound mode action whose Sound a binding drives.
		static void AddWaves(const FActionEventViewContext& Context, TConstArrayView<USoundWave*> Waves);

		// Whether the drag carries assets the context's action takes (see PlayActionCardModel::ResolveSoundDrop).
		static bool CanAcceptSoundDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context);

		// Sets or adds the dragged sounds as PlayActionCardModel::ResolveSoundDrop decides. False, writing nothing, when
		// it takes none of them or none loads.
		static bool DropSounds(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context);

		// Removes the knob's binding in one Value edit, once the context's OnConfirmBindingEdit agrees. A knob no binding
		// drives, or a read-only row, writes nothing.
		static void RemoveKnobBinding(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target);

		// Removes the entry at Index in one Structural edit. The entry's bindings, on its wave and its values, go with it,
		// and each later entry's move down with it.
		static void RemoveWave(const FActionEventViewContext& Context, int32 Index);

		// Binds the knob's value to ParameterName in one Value edit, once the context's OnConfirmBindingEdit agrees. The
		// value takes the parameter's, as an Inspector binding does (see BindingMenu::SeedBoundValue). A read-only row, or
		// a parameter the knob is bound to already, writes nothing.
		static void SetKnobBinding(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, FName ParameterName);

		// Sets the knob's value to ClampKnobValue(Spec, Value), kept within the entry's window (ClampKnobToWindow), in one
		// Value edit. Spec is Target's knob's. A bound value, or a value the knob already holds, writes nothing.
		static void SetKnobValue(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float Value);

		// Sets Sound mode and the action's sound, as the wave of the only entry, in one Structural edit, pruning the
		// parameter store as a Details edit of the sound does. The entry keeps its playback values, its window, fades and
		// release scaled to the new wave's length when a wave replaces a wave (see PlayActionCardModel::ScaleEntryTimeValues).
		// Null leaves the entry empty, so a binding on it keeps an entry to drive. A sound other than a plain wave or a
		// MetaSound, or the one a Sound mode action already holds, writes nothing.
		static void SetSound(const FActionEventViewContext& Context, USoundWave* Sound);

		// Gives the action a new mode of ModeType, a concrete FSoundContainerMode subtype such as a selection rule, in one
		// edit: the entries are conformed to it under the action's rules (see FSoundContainer::SetMode), and the parameter
		// store pruned. One selection rule for another is a Value edit, unless conforming empties entries the card has rows
		// for; any other change is Structural. A mode of that type already set writes nothing, nor does a selector for a
		// Sound mode action whose Sound a binding drives, and an abstract one, with an ensure, nothing either.
		static void SetSoundMode(const FActionEventViewContext& Context, const UScriptStruct& ModeType);

		// Puts Wave in place of the wave of a selector's entry at Index, as a drop on its row does, in one Structural edit.
		// The entry keeps its values, its window, fades and release scaled to the new wave's length (see
		// PlayActionCardModel::ScaleEntryTimeValues). A wave the selector does not pick, the entry's own, or an entry whose
		// wave a binding drives writes nothing.
		static void ReplaceWave(const FActionEventViewContext& Context, int32 Index, USoundWave* Wave);

		// Sets the action's playback mode, as its lanes' Loop toggle does, in one Value edit (see
		// PlayActionCardModel::GetPlaybackMode). The mode already set writes nothing, nor does an action without one.
		static void SetPlaybackMode(const FActionEventViewContext& Context, ESubsonicPlaybackMode Mode);

		// SWidget
		virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	private:
		// Which values a bank of knobs shows.
		enum class EKnobBank : uint8
		{
			// Sound mode: the shared level, pitch and filters, and the one entry's window, fades and release.
			Sound,

			// Selector mode, beside the rows: the shared level, pitch and filters, two by two.
			Shared,

			// An open selector row: every value of its entry.
			Entry
		};

		TSharedRef<SWidget> BuildEmptySlot(bool bIsSelector);
		TSharedRef<SWidget> BuildKnob(const PlayActionCardModel::FKnobTarget& Target);
		TSharedRef<SWidget> BuildKnobBank(EKnobBank Bank, int32 EntryIndex = INDEX_NONE);
		TSharedRef<SWidget> BuildLane(const USoundWave& Wave);
		TSharedRef<SWidget> BuildSelector(const PlayActionCardModel::FCardAction& Action);

		// Wave is the entry's, loaded, which may be of a class a selector does not play; null for an empty entry.
		TSharedRef<SWidget> BuildSelectorRow(int32 Index, const USoundWave* Wave);

		// Builds the open content of the selector row at Index, its lane beside a bank of its entry's values, the first time
		// the row opens: built for every row, the banks would add nine knobs per wave though one row shows at a time.
		void FillSelectorRow(int32 Index);

		// The binding menu for the knob's value, which writes through SetKnobBinding and RemoveKnobBinding.
		TSharedRef<SWidget> MakeBindingMenu(const PlayActionCardModel::FKnobTarget& Target) const;

		// A full lane of the entry at EntryIndex, whose bars and boxes a drag edits as the knobs would.
		TSharedRef<SWidget> MakeEditableLane(const USoundWave& Wave, float Height, int32 EntryIndex);

		// Writes one step of a knob or lane drag, opening the drag's edit on its first change.
		void ApplyDragValue(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float Value);

		void OnKnobArcPositionChanged(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float ArcPosition);
		// The lanes draw the peaks they were built with, so a reimport or edit of a wave they draw rebuilds the row.
		void OnLaneDataInvalidated(const USoundWave& Wave);

		void OnLaneHandleBindRequested(EWaveformLaneHandle Handle, const FVector2D& ScreenPosition, int32 EntryIndex);

		// Bound by shared pointer: the lane reports a drag's end from its own destructor, which runs after this
		// card's members are gone.
		void OnLaneHandleDragEnded();
		void OnLaneHandleDragged(EWaveformLaneHandle Handle, float Value, int32 EntryIndex);
		void OnSoundPicked(const FAssetData& Asset);
		void OnWavePicked(const FAssetData& Asset);

		FActionEventViewContext Context;

		// The selector row showing its lane; INDEX_NONE while every row is closed.
		int32 ExpandedWaveIndex = INDEX_NONE;

		// Each selector row's open area, by entry index, and the wave its content is built for.
		struct FSelectorRowArea
		{
			TSharedPtr<SBox> Area;
			TWeakObjectPtr<const USoundWave> Wave;
			bool bIsFilled = false;
		};
		TMap<int32, FSelectorRowArea> SelectorRowAreas;

		// The open edit of a knob or lane drag, from its first change to its release, so the drag is one undo
		// entry. Destroying the card mid-drag closes it.
		TUniquePtr<FScopedActionEdit> PendingDragEdit;

		// The dragged value as PendingDragEdit opened, which a lane drag of a level above the knob's range falls from.
		float PendingDragStartValue = 0.0f;

		// Resolved on drag enter and cleared on leave or drop, so painting never resolves the action.
		bool bIsAcceptingSoundDrag = false;
	};

	// Header summary of a collapsed card: the first wave's lane and name, a count of any other waves, or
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
