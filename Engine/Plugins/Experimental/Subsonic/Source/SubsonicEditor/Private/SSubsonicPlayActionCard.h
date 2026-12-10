// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/CoreMiscDefines.h"
#include "SubsonicActionEventViewCustomization.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Containers/Map.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/Layout/SBox.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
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

namespace UE::Subsonic::Core
{
	struct FSubsonicEventActionBase;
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
	class FSoundContainerEditSource;

	// Asks, with Bind and Cancel, whether binding BindingPath of ActionBase, of the type ActionStruct, may remove the bindings
	// it replaces: those inside a whole sound container, or those on a wave's entry values. True, asking nothing, while there are none.
	bool ConfirmSoundBindingReplacements(const Core::FSubsonicEventActionBase& ActionBase, const UScriptStruct& ActionStruct, FName BindingPath);

	/**
	 * Body of the card of an action that plays from a sound container (see PlayActionCardModel::FCardAction): Play Source's,
	 * and Play Sound's. In Sound mode, the wave's lane, or a slot taking a dropped or picked sound while there
	 * is none, beside a knob for each playback value: the shared level, pitch and filters, and the one entry's window,
	 * fades and release. In Selector mode, a row per wave above a slot adding more, beside a square of knobs for the
	 * shared level, pitch and filters. A row opens, one at a time, to show the wave's lane beside a knob for each of its
	 * own values: its window, fades and release, and level, pitch and filters that stack on the shared ones.
	 *
	 * The knob banks and the lanes are the ones a sound container's details share (see SSubsonicSoundContainerKnobBank
	 * and SSubsonicSoundContainerLane), over a source that edits the action and offers its bindings. Every knob and
	 * lane box offers a binding button on hover, which opens the binding menu for its value (see
	 * BindingMenu::MakeMenu), drawn alike on both (see FWaveformLaneStyle::BindButtonBrush): a broken chain on grey, or
	 * a linked chain on blue while the value is bound, which keeps the button in view. A bound knob's tooltip names the
	 * parameter and whether the Event or the Collection defines it; a bound box reads the parameter's name.
	 *
	 * The Loop toggle sets the container's playback mode: in Sound mode at the lane's top right, and in Selector mode at
	 * the top right of the shared knobs, as every wave shares it. While the action loops, an entry's stop and decay have
	 * no bind button, and turning the loop on removes their bindings (see SoundContainer::IsBindingLeftOutByLoop).
	 *
	 * A full lane's bind button, before its Play button, its browse-to-wave button and, in Sound mode, its Loop toggle,
	 * binds the entry's wave, and the one that ends the action row's sentence binds the whole container (see
	 * MakeContainerBindButton), after asking, with Bind and Cancel, when it would remove the bindings inside it. As a
	 * knob's, each shows while its lane or row is hovered, and always while it holds a binding of its own. A lane draws
	 * a wave a binding supplies, and its envelope, in a desaturated binding blue, as values it inherits, its header
	 * ends with "(Bound to '<Parameter>')", and an entry the binding's default leaves empty opens to an empty lane with
	 * the same buttons. A binding on a wave alone holds its entry's values at their defaults, so its lane draws no
	 * envelope, bars or boxes, and its knobs take no edit or binding (see PlayActionCardModel::IsKnobHeldAtDefault).
	 * While the whole container is bound, the card shows the parameter's default, and every control is disabled, the
	 * shared knobs' bindings included, as the parameter supplies all of it (see PlayActionCardModel::IsContainerBound).
	 * A drag of sounds onto what a binding supplies is refused, saying so on the drag. The card rebuilds itself in
	 * place once a binding gives its entries other waves.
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
		// playback values. An empty entry takes a wave before any is appended, its time values scaled to the wave's length
		// from the knobs' default span (see PlayActionCardModel::ScaleEntryTimeValues). A selector keeps its rule; any other
		// mode becomes a Random selector (see PlayActionCardModel::AddWaves). Writes nothing for
		// a selector when no wave is new, nor for a Sound mode action whose Sound a binding drives.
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
		// and each later entry's move down with it (see PlayActionCardModel::RemoveWave).
		static void RemoveWave(const FActionEventViewContext& Context, int32 Index);

		// Returns the knob's value to its default, as SetKnobValue sets it, and the randomizing of a value that can randomize
		// to its own default, off with no random offset, in one Value edit, as Ctrl+click and
		// Reset to Default do. A value the knob cannot edit keeps it, a read-only row or a binding on the whole container
		// keeps the randomizing, and a knob at its defaults writes nothing.
		static void ResetKnob(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec);

		// Binds the knob's value to ParameterName in one Value edit, once the context's OnConfirmBindingEdit agrees. The
		// value takes the parameter's, as an Inspector binding does (see BindingMenu::SeedBoundValue). A read-only row, or
		// a parameter the knob is bound to already, writes nothing.
		static void SetKnobBinding(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, FName ParameterName);

		// Sets the random offset of the knob's value, floored at zero, in one Value edit, a value a binding drives included.
		// Nothing while the value does not randomize, or for an offset the knob already holds (see
		// PlayActionCardModel::CanRandomizeKnob).
		static void SetKnobRandomOffset(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, float Offset);

		// Turns randomizing of the knob's value on or off in one Value edit. Turning it off sets the offset back to zero, as a
		// play reads only the offset. Nothing on a read-only row, while a binding drives the whole container, which supplies
		// the shared values, for a knob that cannot randomize, or for the state the value is in already.
		static void SetKnobRandomized(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, bool bRandomize);

		// Sets the knob's value to ClampKnobValue(Spec, Value), kept within the entry's window (ClampKnobToWindow), in one
		// Value edit. Spec is Target's knob's. A bound value, or a value the knob already holds, writes nothing.
		static void SetKnobValue(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float Value);

		// Sets Sound mode and the action's sound, as the wave of the only entry, in one Structural edit, pruning the
		// parameter store as a Details edit of the sound does. The entry keeps its playback values, its window, fades and
		// release scaled to the new wave's length when a wave replaces a wave or no sound (see
		// PlayActionCardModel::ScaleEntryTimeValues).
		// Null leaves the entry empty, so a binding on it keeps an entry to drive. A sound other than a plain wave or a
		// MetaSound, or the one a Sound mode action already holds, writes nothing.
		static void SetSound(const FActionEventViewContext& Context, USoundWave* Sound);

		// Gives the action a new mode of ModeType, a concrete FSoundContainerMode subtype such as a selection rule, in one
		// edit: the entries are conformed to it under the action's rules (see PlayActionCardModel::SwitchSoundMode), and the
		// parameter store pruned. One selection rule for another is a Value edit, unless conforming empties entries the card
		// has rows for; any other change is Structural. A mode of that type already set writes nothing, nor does a selector
		// for a Sound mode action whose Sound a binding drives, and an abstract one, with an ensure, nothing either.
		static void SetSoundMode(const FActionEventViewContext& Context, const UScriptStruct& ModeType);

		// Puts Wave in place of the wave of a selector's entry at Index, as a drop on its row does, in one Structural edit.
		// The entry keeps its values, its window, fades and release scaled to the new wave's length from its old wave's, or
		// from the knobs' default span for an entry with none (see PlayActionCardModel::ScaleEntryTimeValues). A wave the
		// selector does not pick, the entry's own, or an entry whose wave a binding drives writes nothing.
		static void ReplaceWave(const FActionEventViewContext& Context, int32 Index, USoundWave* Wave);

		// Sets the action's playback mode, as its Loop toggle does, in one Value edit (see PlayActionCardModel::GetPlaybackMode),
		// which for a loop also removes the bindings the loop leaves out (see SoundContainer::RemoveBindingsLeftOutByLoop). The
		// mode already set writes nothing, nor does an action without one, or one whose whole container a binding supplies.
		static void SetPlaybackMode(const FActionEventViewContext& Context, ESubsonicPlaybackMode Mode);

		// Binds the wave of the entry at EntryIndex to ParameterName in one Structural edit, once the context's
		// OnConfirmBindingEdit agrees. The entry takes the parameter's wave, as an Inspector binding does, which its lane
		// shows in the binding color. A read-only row, a wave a binding on its entry or the container drives, or the
		// parameter it is bound to already, writes nothing.
		static void SetWaveBinding(const FActionEventViewContext& Context, int32 EntryIndex, FName ParameterName);

		// Binds the whole sound container to ParameterName in one Structural edit, once the context's OnConfirmBindingEdit
		// agrees, and removes the bindings inside it in the same edit, its shared values' included, since the container's
		// binding supplies all of it (see SoundContainer::FindBindingsInContainer). The container takes the parameter's value,
		// which the card shows. A read-only row, or the parameter it is bound to already, writes nothing. The bind button asks
		// first when the edit would remove any binding.
		static void SetContainerBinding(const FActionEventViewContext& Context, FName ParameterName);

		// Removes the binding on the wave of the entry at EntryIndex, or on the whole container, in one Value edit, once the
		// context's OnConfirmBindingEdit agrees. The value keeps what the binding last gave it. None to remove, or a
		// read-only row, writes nothing.
		static void RemoveWaveBinding(const FActionEventViewContext& Context, int32 EntryIndex);
		static void RemoveContainerBinding(const FActionEventViewContext& Context);

		// The bind button that ends the action row's sentence for an action that plays from a sound container. It binds the
		// whole container, as each lane's binds its wave. As a knob's, it shows while IsRowHovered says the row's header line
		// is hovered or its menu is open, and always while the container is bound.
		static TSharedRef<SWidget> MakeContainerBindButton(const FActionEventViewContext& Context, TFunction<bool()> IsRowHovered);

		// SWidget
		virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	private:
		// Builds the card over the action as it stands, replacing what an earlier build made: at construction, and again in
		// place once a binding gives the entries other waves or the bindings on them change (see Tick), which the view's
		// refresh would do only by rebuilding the whole event tree.
		void BuildContent();

		TSharedRef<SWidget> BuildEmptySlot(bool bIsSelector);

		// A lane for the entry at EntryIndex whose bound wave the binding's default leaves empty, or for the whole container
		// when its binding's default holds no entry (EntryIndex INDEX_NONE): empty, reading "None (Bound to '<Parameter>')", in
		// a slot of its own (BuildBoundEmptyLane) or bare (MakeBoundEmptyLane), Height tall. An entry's carries a full lane's
		// bind and Browse To buttons, and in Sound mode its Loop toggle.
		TSharedRef<SWidget> BuildBoundEmptyLane(int32 EntryIndex);
		TSharedRef<SWidget> MakeBoundEmptyLane(int32 EntryIndex, float Height);
		TSharedRef<SWidget> BuildLane(const USoundWave& Wave);
		TSharedRef<SWidget> BuildSelector(const PlayActionCardModel::FCardAction& Action);

		// Wave is the entry's, loaded, which may be of a class a selector does not play; null for an empty entry.
		TSharedRef<SWidget> BuildSelectorRow(int32 Index, const USoundWave* Wave);

		// Builds the open content of the selector row at Index, its lane beside a bank of its entry's values, the first time
		// the row opens: built for every row, the banks would add nine knobs per wave though one row shows at a time.
		void FillSelectorRow(int32 Index);

		// The lanes draw the peaks they were built with, so a reimport or edit of a wave they draw rebuilds the row.
		void OnLaneDataInvalidated(const USoundWave& Wave);

		void OnSoundPicked(const FAssetData& Asset);
		void OnWavePicked(const FAssetData& Asset);

		FActionEventViewContext Context;

		// What the card's knob banks and lanes edit through, which holds the drag in progress.
		TSharedPtr<FSoundContainerEditSource> Source;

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

		// Resolved on drag enter and cleared on leave or drop, so painting never resolves the action.
		bool bIsAcceptingSoundDrag = false;

		// Why the card refuses the sounds dragged over it, as a binding supplies them, shown on the drag; empty otherwise.
		FText SoundDragRefusal;

		// The waves the entries named, the mode, and the bindings that decide what the card builds, as it was built over
		// them. A binding can give the entries other waves with no edit to the card, as a parameter's new default does
		// through the collection's rebind, so Tick rebuilds the card once they differ.
		TArray<FSoftObjectPath> BuiltWavePaths;
		const UScriptStruct* BuiltModeType = nullptr;
		uint32 BuiltBindingsHash = 0;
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

		// Rebuilds the summary in place once a binding gives the entries other waves, as the card does.
		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	private:
		void BuildContent();

		FActionEventViewContext Context;

		// What the summary's mini lane reads.
		TSharedPtr<FSoundContainerEditSource> Source;

		TArray<FSoftObjectPath> BuiltWavePaths;
		const UScriptStruct* BuiltModeType = nullptr;
	};
} // namespace UE::Subsonic::Editor
