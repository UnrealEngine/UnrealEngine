// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEventCollection.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class UScriptStruct;

namespace UE::Subsonic
{
	class USubsonicEventCollection;
} // namespace UE::Subsonic


/**
 * Audio handles in the editor: the action members that address an object a data store holds, and the handles the
 * editor offers them. SubsonicDataStoreHandle.h describes the model.
 *
 * A member addresses an object when its type is a handle type, such as FGeneratorSourceHandle. Nothing registers: the
 * handle selectors on action cards and in the Inspector follow the type. A member's handle is its binding, by the
 * handle's name. Setting the name binds the member, and the collection then declares the handle as a hidden
 * collection parameter, which the Variables tab lists under its handle type. A member offers the handles of its type
 * that the edited collection declares, its own and those it inherits. A handle lasts while an action of the
 * collection binds it.
 *
 * Replacing an action's type keeps the handles the new type can still address. A new action, or a retyped one left
 * without a handle, is asked for one on its card (see FEventCollectionEditor). While there is no handle of the
 * member's type to choose, the selector suggests a name (see MakeDefaultName). Lists put the names used most recently
 * first (FNameRecency) and the rest alphabetically.
 *
 * Events, collection parameters and handles share one namespace, so a new name or a rename is refused when anything
 * else holds it; giving the name of an existing handle of the member's type picks it. Only the collection declaring a
 * handle renames it or edits its tags and description: the rename renames its entry, and the collection's own actions
 * follow. A collection referencing the renamed one keeps the old name, which it declares itself on its next sync.
 */
namespace UE::Subsonic::Editor::AudioHandleTypes
{
	using FAudioHandleSlot = Core::DataStoreNames::FAudioHandleSlot;

	// The handle members of ActionStruct (see Core::DataStoreNames::FindAudioHandleSlots).
	TArray<FAudioHandleSlot> FindAudioHandleSlots(const UScriptStruct& ActionStruct);

	// The slots of FindAudioHandleSlots(ActionStruct) that Action shows (see Core::DataStoreNames::FindUsedAudioHandleSlots).
	TArray<FAudioHandleSlot> FindUsedAudioHandleSlots(const UScriptStruct& ActionStruct, const Core::FSubsonicEventActionBase& Action);

	// The name the member at MemberPath binds to; NAME_None when it names nothing.
	FName GetSlotName(const Core::FSubsonicEventActionBase& Action, FName MemberPath);

	// Binds the member at MemberPath to Name, or unbinds it for NAME_None. The collection declares a new name on its next
	// sync (see Core::FSubsonicEventCollectionDefinition::SyncAudioHandles).
	void SetSlotName(Core::FSubsonicEventActionBase& Action, FName MemberPath, FName Name);

	// Sets each slot of FindAudioHandleSlots(ActionStruct), in order, to the matching entry of Names.
	void SetSlotNames(const UScriptStruct& ActionStruct, Core::FSubsonicEventActionBase& Action, TConstArrayView<FName> Names);

	// A handle type as the user reads it, its DisplayName: "Source".
	FText GetDisplayName(const UScriptStruct* HandleType);

	// A handle type's name for several of its handles, its PluralName metadata ("Sources"), or its DisplayName without one.
	FText GetPluralDisplayName(const UScriptStruct* HandleType);

	// The names of HandleType that Definition declares, its own and those it inherits, without repeats.
	TArray<FName> CollectNames(const Core::FSubsonicEventCollectionDefinition& Definition, const UScriptStruct& HandleType);

	// The names CollectNames finds in Collection, ordered for listing: the editor's most recently used first.
	TArray<FName> GetNamesToOffer(const USubsonicEventCollection& Collection, const UScriptStruct& HandleType);

	// Records that Name was just used, so GetNamesToOffer lists it first.
	void NoteNameUsed(const UScriptStruct& HandleType, FName Name);

	// The names of PreviousAction that an action of NewStruct takes over, one per slot of FindAudioHandleSlots(NewStruct)
	// and NAME_None where nothing carries over. A slot takes the name of a previous slot of its type.
	TArray<FName> GetCarriedNames(const UScriptStruct& NewStruct, const TInstancedStruct<Core::FSubsonicEventActionBase>* PreviousAction);

	// Adds each name the shown handle members of ActionDefinition bind to InOutNames, once.
	void AppendBoundNames(const Core::FSubsonicEventActionDefinition& ActionDefinition, TArray<FName>& InOutNames);

	// For Actions just pasted into Definition: rebinds each shown handle member whose name an event or collection parameter
	// of Definition holds, other than an audio object of the member's type, to the first free Name_N. Every action that
	// used the name gets the same one, so that pasted actions sharing an audio object still share it. A free name is held
	// by no event or collection parameter of Definition and bound by no other member of Actions. Returns whether anything
	// was rebound.
	bool RebindClashingNames(const Core::FSubsonicEventCollectionDefinition& Definition, TConstArrayView<Core::FSubsonicEventActionDefinition*> Actions);

	// Why Text cannot be a name, or empty text when nothing is wrong with it. Blank text names nothing yet is no
	// error, so it can be typed through. Creates no FName, as it runs for every keystroke.
	FText GetNameError(const FString& Text);

	// Reads Text as a name: trimmed, sanitized into the parameter bag key it is stored as, and NAME_None when it is blank
	// or GetNameError faults it.
	FName ParseName(const FString& Text);

	// The name a selector suggests for a new object of HandleType while there is no name of the type to choose: the type's
	// DefaultName metadata (see Core::FDataStoreHandle) numbered from 01, such as Source_01, with the lowest number
	// IsNameFree accepts. NAME_None when the type has no DefaultName, or when IsNameFree refuses every number tried.
	FName MakeDefaultName(const UScriptStruct& HandleType, TFunctionRef<bool(FName)> IsNameFree);

	// Why Text cannot name a new object of HandleType in Definition, or empty text when nothing is wrong with it:
	// GetNameError's faults, and a name an event, a collection parameter or a name of another type holds. A name of
	// HandleType is no fault, since giving it picks that name.
	FText GetNewNameError(const Core::FSubsonicEventCollectionDefinition& Definition, const UScriptStruct& HandleType, const FString& Text);

	// Why Text cannot rename OldName in Definition, or empty text when nothing is wrong with it: GetNameError's faults,
	// and a name anything other than OldName holds, in any case.
	FText GetRenameError(const Core::FSubsonicEventCollectionDefinition& Definition, const FString& Text, FName OldName);

	// Renames the handle OldName of HandleType, which Definition declares, to NewName: its entry is renamed, and every shown
	// member of HandleType of Definition's own actions holding OldName, in any case, then binds to NewName. Changes nothing
	// for an inherited handle, which only the collection declaring it renames, or when another local entry holds NewName.
	// Returns whether anything changed.
	bool RenameHandle(Core::FSubsonicEventCollectionDefinition& Definition, const UScriptStruct& HandleType, FName OldName, FName NewName);

	// Whether Definition declares the handle Name of HandleType itself, as renaming Name there needs (see RenameHandle).
	bool IsLocalHandle(const Core::FSubsonicEventCollectionDefinition& Definition, const UScriptStruct& HandleType, FName Name);

	// RenameHandle on Collection's definition as one undoable edit that also refreshes the loaded collections referencing
	// Collection, and leads the recent names with NewName. Records nothing when nothing changed.
	bool RenameHandle(USubsonicEventCollection& Collection, const UScriptStruct& HandleType, FName OldName, FName NewName);

	// A tag the user typed: trimmed, and NAME_None when it is blank or GetNameError faults it.
	FName ParseTag(const FString& Text);

	// Whether SetHandleTags would change the tags of Name, a handle Definition declares itself.
	bool WouldChangeHandleTags(const Core::FSubsonicEventCollectionDefinition& Definition, FName Name, TArray<FName> Tags);

	// Sets the tags of Name, a handle Definition declares itself (see Core::DataStoreNames::NormalizeTags). Call it inside
	// a transaction that modifies the collection.
	void SetHandleTags(Core::FSubsonicEventCollectionDefinition& Definition, FName Name, TArray<FName> Tags);

	// Sets the tags of Name, a handle Collection declares itself, as one undoable edit (see
	// Core::DataStoreNames::NormalizeTags). Returns whether the tags changed.
	bool SetHandleTags(USubsonicEventCollection& Collection, FName Name, TArray<FName> Tags);

	// Every tag on the handles Collection shows, its own and inherited ones, and on the own handles of every collection
	// inheriting from it, directly or through others, sorted. A loaded collection is read as it is now; one that isn't
	// loaded is read from the editor's collection registry, which holds what it was last saved with.
	TArray<FName> CollectTagsInUse(const USubsonicEventCollection& Collection);

	// The description of the handle Name that Definition shows: its own entry's, or else the first ancestor's that declares
	// it. Empty when the handle has none.
	FText GetHandleDescription(const Core::FSubsonicEventCollectionDefinition& Definition, FName Name);

	// Whether SetHandleDescription would change the description of Name, a handle Definition declares itself.
	bool WouldChangeHandleDescription(const Core::FSubsonicEventCollectionDefinition& Definition, FName Name, const FText& Description);

	// Sets the description of Name, a handle Definition declares itself. Call it inside a transaction that modifies the collection.
	void SetHandleDescription(Core::FSubsonicEventCollectionDefinition& Definition, FName Name, const FText& Description);

	// Sets the description of Name, a handle Collection declares itself, as one undoable edit. Returns whether it changed.
	bool SetHandleDescription(USubsonicEventCollection& Collection, FName Name, const FText& Description);

	/**
	 * Which names the user used most recently, per handle type. Lives as long as the editor session and is shared by
	 * every open collection, so a name chosen in one collection leads the lists of the others.
	 */
	class FNameRecency
	{
	public:
		// Names remembered per handle type; older ones fall off.
		static constexpr int32 MaxRecentNames = 64;

		// Moves Name to the front of HandleType's recent names.
		void Touch(FName HandleType, FName Name);

		// Orders Names with the recent ones first, most recent leading, and the rest alphabetically after them.
		void Sort(FName HandleType, TArray<FName>& InOutNames) const;

	private:
		// Most recent first.
		TMap<FName, TArray<FName>> RecentNamesByType;
	};
} // namespace UE::Subsonic::Editor::AudioHandleTypes
