// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "UObject/NameTypes.h"

class UObject;
class UScriptStruct;

namespace UE::Subsonic
{
	class USubsonicEventCollection;
}

// Collection edits shared by the Event Collection Editor and its scripting subsystem. Call each inside a transaction.
namespace UE::Subsonic::Editor
{
	// Calls OnPostDuplicate on each action an edit copied into Collection. Call it inside that edit's transaction.
	void CallOnPostDuplicate(USubsonicEventCollection& Collection, TConstArrayView<Core::FSubsonicEventActionDefinition*> CopiedActions);

	namespace EventCollectionEdits
	{
		// A new action of ActionType; it gets a default name unless it shows an audio handle member, which the user names.
		TInstancedStruct<Core::FSubsonicEventActionBase> MakeDefaultAction(const UScriptStruct& ActionType, const Core::FEventHandle& EventHandle);

		// Fits actions copied into Collection: renames handle names it already holds and gives each instanced mix its own copy.
		void AdoptCopiedActions(USubsonicEventCollection& Collection, Core::FSubsonicEventCollectionDefinition& Definition, TConstArrayView<Core::FSubsonicEventActionDefinition*> CopiedActions);

		// Moves an action so it lands at TargetIndex in TargetEvent, clamped to the target's range. Returns where it landed, or
		// INDEX_NONE when either event or the action is missing.
		int32 MoveAction(Core::FSubsonicEventCollectionDefinition& Definition, const Core::FActionHandle& SourceAction, const Core::FEventHandle& TargetEvent, int32 TargetIndex);

		// Copies the inherited event EventName into Collection, if it isn't local already.
		void OverrideInheritedEvent(USubsonicEventCollection& Collection, Core::FSubsonicEventCollectionDefinition& Definition, FName EventName);

		// Whether the nearest ancestor that defines EventName has it private, so an override of it can't be made public.
		bool IsPrivateInAncestor(const Core::FSubsonicEventCollectionDefinition& Definition, FName EventName);

		// Makes a local event public or private; making it private clears its auto-audition.
		void SetEventPublic(Core::FSubsonicEventCollectionDefinition& Definition, const Core::FEventHandle& EventHandle, bool bIsPublic);
	} // namespace EventCollectionEdits

	// What a selection pointed at before an edit.
	struct FEventCollectionSelectionSnapshot
	{
		// An event row when Index is INDEX_NONE, nothing when the event name is None.
		Core::FActionHandle Selection;

		// The selected action's memory, compared after the edit and never read.
		const void* ActionMemory = nullptr;

		// The ancestor that defined the selected event, null for a local one; compared after the edit and never read.
		const UObject* EventSource = nullptr;

		TArray<FName> EventNames;
	};

	FEventCollectionSelectionSnapshot SnapshotSelection(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FActionHandle& Selection);

	// Where a snapshot's selection is after an edit: the same action wherever it moved, else the action now at its index (the
	// next one after a removal, the last one when it was last), else its event. Either follows its event's rename, including
	// the rename of an override, which leaves an ancestor's event under the old name.
	Core::FActionHandle ResolveSelection(const Core::FSubsonicEventCollectionDefinition& Definition, const FEventCollectionSelectionSnapshot& Snapshot);
} // namespace UE::Subsonic::Editor
