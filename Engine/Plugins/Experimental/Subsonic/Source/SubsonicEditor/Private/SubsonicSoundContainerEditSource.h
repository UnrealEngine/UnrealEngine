// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class IPropertyHandle;
class SWidget;

namespace UE::Subsonic
{
	enum class ESubsonicPlaybackMode : uint8;
	struct FSoundContainer;
}

namespace UE::Subsonic::Editor
{
	// How a write of an edit applies (see ISoundContainerEdit::Write).
	enum class ESoundContainerEditStep : uint8
	{
		// The edit's change, as a typed value or a menu entry makes it.
		Final,

		// One step of a drag, which the audition follows. The edit's end sends the last step again as its change.
		Interactive
	};

	/** One undoable edit of a sound container, open from its construction until its destruction commits it. */
	class ISoundContainerEdit
	{
	public:
		virtual ~ISoundContainerEdit() = default;

		// Runs WriteSounds on each container the edit writes, an action's own or the one each object a details panel shows
		// holds, with that container's card action, which an edit weighs the container's own window and bindings with. Then
		// applies what it wrote as Step says. False, running nothing, when the edit can write none.
		virtual bool Write(TFunctionRef<void(FSoundContainer& Sounds, const PlayActionCardModel::FCardAction& Action)> WriteSounds, ESoundContainerEditStep Step) = 0;
	};

	/**
	 * What a sound container's knob banks and lanes edit through (see SSubsonicSoundContainerKnobBank and
	 * SSubsonicSoundContainerLane): the container, read through its card action, and how an edit of it opens. The action
	 * card's source edits an action's container and offers the action's bindings on its knobs, lane boxes and lanes. A
	 * details panel's source (FPropertySoundContainerSource) edits a property's container, which takes no binding.
	 *
	 * Each knob edit below is one undoable edit, which weighs every container the source edits on its own (see
	 * ForEachCardAction): it writes nothing while none would change, and keeps each within its own window. A drag of a knob,
	 * or of a lane's bar or box, is one edit from its first change to its release, which the source holds open, so the drag
	 * stays one undo entry, and destroying the source mid-drag commits it.
	 */
	class FSoundContainerEditSource
	{
	public:
		virtual ~FSoundContainerEditSource() = default;

		// The container's card action, resolved again on each call, as the widgets outlive the memory they were built over.
		// Unset while the container resolves nothing. A details panel's source resolves the first object's, which the widgets
		// show.
		virtual TOptional<PlayActionCardModel::FCardAction> FindCardAction() const = 0;

		// Runs Visit on the card action of each container the source edits, which an edit checks before it writes: by default
		// the one FindCardAction resolves, and for a details panel's source the one each object it shows holds.
		virtual void ForEachCardAction(TFunctionRef<void(const PlayActionCardModel::FCardAction& Action)> Visit) const;

		// Whether nothing may write the container, as on an inherited action row.
		virtual bool IsReadOnly() const = 0;

		// Opens one undoable edit that Description names. Null while nothing can write the container.
		[[nodiscard]] virtual TUniquePtr<ISoundContainerEdit> BeginEdit(const FText& Description) const = 0;

		// Sets the container's playback mode in one edit, as its Loop toggle does. The mode already set writes nothing, nor does
		// a container without one (see PlayActionCardModel::GetPlaybackMode), or one a binding supplies whole.
		virtual void SetPlaybackMode(ESubsonicPlaybackMode Mode) const;

		// What a knob's tooltip says in place of its value's description while IsReadOnly. Empty keeps the description.
		virtual FText GetReadOnlyToolTip() const;

		// What a binding drives a knob's value with, said first in the knob's tooltip: a binding of the value's own, or one on
		// what holds the value, such as its entry or the container. Empty while none does, as always for a container no action
		// holds.
		virtual FText DescribeKnobBinding(const PlayActionCardModel::FKnobTarget& Target) const;

		// The parameter a binding of the value's own drives it with, which a lane box shows in place of its value. None while
		// the value has no binding of its own.
		virtual FName FindKnobBinding(const PlayActionCardModel::FKnobTarget& Target) const;

		// Whether the value can take a binding, or change or lose the one it has.
		virtual bool CanBindKnob(const PlayActionCardModel::FKnobTarget& Target) const;

		// Why a lane box's bind button takes no press while its value can take a binding: no parameter could drive the value.
		// Empty otherwise.
		virtual FText FindKnobBindBlockedReason(const PlayActionCardModel::FKnobTarget& Target) const;

		// The bind button over a knob's top right, shown while IsHoverSpaceHovered says the knob's column is hovered. Null for
		// a knob with no bind button.
		virtual TSharedPtr<SWidget> MakeKnobBindButton(const PlayActionCardModel::FKnobTarget& Target, TFunction<bool()> IsHoverSpaceHovered) const;

		// The binding menu of the value, which a lane box's bind button opens. Null while the value takes no binding.
		virtual TSharedPtr<SWidget> MakeKnobBindingMenu(const PlayActionCardModel::FKnobTarget& Target) const;

		// The bind button of the wave of the entry at EntryIndex, before a lane's Browse To button, shown while IsLaneHovered
		// says the lane is hovered. Null for a lane with no bind button.
		virtual TSharedPtr<SWidget> MakeWaveBindButton(int32 EntryIndex, TFunction<bool()> IsLaneHovered) const;

		// False while nothing may write, for a value the container's settings leave out (see PlayActionCardModel::IsKnobApplied),
		// while a binding drives the knob's value, and while a binding of its own supplies the wave of its entry, which holds the
		// entry's values at their defaults.
		bool CanEditKnob(const PlayActionCardModel::FKnobTarget& Target) const;

		// Whether the knob's randomizing takes an edit, turning it on or off or setting its offset from the readout or an Alt
		// drag: while something may write, for a knob that can randomize and a value the container's settings apply, while no
		// binding drives the whole container, which then supplies every value with its randomizing, nor the wave of the knob's
		// entry, which holds the entry's values at their defaults. A binding on the value itself leaves its randomizing to
		// edit, as each play moves the bound value by the offset.
		bool CanEditKnobRandomization(const PlayActionCardModel::FKnobTarget& Target) const;

		// Returns the knob's value to its default, as SetKnobValue sets it, and the randomizing of a value that can randomize
		// to its own default, off with no random offset, in one edit, as Ctrl+click and Reset to Default do. A value the knob
		// cannot edit keeps it, randomizing that takes no edit stays, and a knob at its defaults writes nothing.
		void ResetKnob(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec) const;

		// Sets the random offset of the knob's value, floored at zero, in one edit, a value a binding drives included. Nothing
		// while the value does not randomize, or for an offset the knob already holds.
		void SetKnobRandomOffset(const PlayActionCardModel::FKnobTarget& Target, float Offset) const;

		// Turns randomizing of the knob's value on or off in one edit. Turning it off sets the offset back to zero, as a play
		// reads only the offset. Nothing while the randomizing takes no edit, or for the state it is in already.
		void SetKnobRandomized(const PlayActionCardModel::FKnobTarget& Target, bool bRandomize) const;

		// Sets the knob's value to PlayActionCardModel::ClampKnobValue(Spec, Value), kept within the entry's window
		// (PlayActionCardModel::ClampKnobToWindow), in one edit. Spec is Target's knob's. A bound value, or a value the knob
		// already holds, writes nothing.
		void SetKnobValue(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float Value) const;

		// Writes one step of a drag of the knob's value, kept as SetKnobValue keeps it, opening the drag's edit on its first
		// change, so a press that moves nothing leaves no undo entry.
		void DragKnobValue(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float Value);

		// Starts a drag that sets the knob's random offset rather than its value, as an Alt drag of a knob does, until EndDrag.
		// Starts none for a value whose randomizing takes no edit, nor for a bypassed filter, which a play leaves bypassed, nor
		// while another drag is underway. True while an offset drag is underway after the call.
		bool BeginKnobOffsetDrag(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec);

		// Writes one step of an offset drag (see BeginKnobOffsetDrag): the top of the span a play picks within follows the drag
		// from where it stood as the drag began, setting the offset, and randomizing turns on, in the drag's one edit.
		// ArcPosition is the knob's, 0 at the start of its arc and 1 at its end.
		void DragKnobOffset(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float ArcPosition);

		// The knob's value as the drag's edit opened, or its value now before any drag's edit is open, which a lane drag of a
		// level above the knob's range falls from.
		float GetDragStartValue(const PlayActionCardModel::FKnobTarget& Target) const;

		// Ends the drag underway, committing its edit.
		void EndDrag();

		// Whether a drag's edit is open: from the drag's first change to its release.
		bool IsDragging() const;

		// Whether an offset drag is underway (see BeginKnobOffsetDrag).
		bool IsDraggingKnobOffset() const;

	private:
		// As CanEditKnob and CanEditKnobRandomization, for the container of Action.
		bool CanEditKnobOf(const PlayActionCardModel::FCardAction& Action, const PlayActionCardModel::FKnobTarget& Target) const;
		bool CanEditKnobRandomizationOf(const PlayActionCardModel::FCardAction& Action, const PlayActionCardModel::FKnobTarget& Target) const;

		TUniquePtr<ISoundContainerEdit> PendingDragEdit;

		// The dragged value as PendingDragEdit opened.
		float PendingDragStartValue = 0.0f;

		// Where the top of the span and the drag stood as an offset drag began, in arc positions.
		struct FPendingOffsetDrag
		{
			float UpperArcAtPress = 0.0f;
			float DragArcAtPress = 0.0f;
		};
		TOptional<FPendingOffsetDrag> PendingOffsetDrag;
	};

	/**
	 * The source of an FSoundContainer a details panel shows (see FSoundContainerCustomization). The widgets show the first
	 * object's container, and each edit writes the container each object holds, as the panel's own rows do: it works on a
	 * copy of each and sets each object's own value through the handle (IPropertyHandle::SetPerObjectValues), so the owners
	 * hear of it, an undo restores it, and a change to a Blueprint default reaches the instances that kept the old one. A
	 * drag's steps go out as Interactive changes, so the audition of a collection parameter follows them. The container
	 * takes no binding, and plays under PlayActionCardModel::GetConsumerWithoutAction's rules.
	 */
	class FPropertySoundContainerSource final : public FSoundContainerEditSource
	{
	public:
		explicit FPropertySoundContainerSource(const TSharedRef<IPropertyHandle>& InPropertyHandle);

		// FSoundContainerEditSource
		virtual TOptional<PlayActionCardModel::FCardAction> FindCardAction() const override;
		virtual void ForEachCardAction(TFunctionRef<void(const PlayActionCardModel::FCardAction& Action)> Visit) const override;
		virtual bool IsReadOnly() const override;
		virtual TUniquePtr<ISoundContainerEdit> BeginEdit(const FText& Description) const override;

		// The container each object the panel shows holds. Empty once the handle no longer resolves, as after the panel
		// rebuilds its rows.
		TArray<FSoundContainer*> GetContainers() const;

		const TSharedRef<IPropertyHandle>& GetPropertyHandle() const
		{
			return PropertyHandle;
		}

	private:
		TSharedRef<IPropertyHandle> PropertyHandle;
	};
} // namespace UE::Subsonic::Editor
