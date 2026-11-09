// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "UObject/NameTypes.h"

class UScriptStruct;

namespace UE::Subsonic
{
	class USubsonicEventCollection;
} // namespace UE::Subsonic


/**
 * Name types: which FName members of an action name an object a data store holds, and the names the editor offers for them.
 *
 * An action member that names an object a data store owns, such as an audio component or a generator source,
 * carries meta = (SubsonicNameType = "<Type>") beside NoBinding. Members of one type name objects in one pool, so a
 * Stop action offers the names a Play action authored. A new kind of named object needs only a new type on its
 * action's name member: nothing registers, and the name selectors on action cards and in the Inspector follow the
 * marker.
 *
 * A member offers the names the edited collection's effective events -- its own and those of every collection it
 * references -- already author for its type. A name exists while some action carries it, so renaming the last action
 * that carries one takes it off every list.
 *
 * Replacing an action's type keeps the names the new type can still address. A new action, or a retyped one left
 * without a name, is asked for it on its card (see FEventCollectionEditor). Lists put the names used most recently
 * first (FNameRecency) and the rest alphabetically.
 *
 * Renaming a name renames it on every member of its type in the edited collection's own events. Referenced collections
 * keep the old name, so an action there that shared the name no longer shares data with the renamed ones. A name the
 * pool already has is refused, as renaming to it would merge the two.
 */
namespace UE::Subsonic::Editor::NameTypes
{
	// Metadata key on an action's FName member that marks it as naming an object a data store holds; its value is the name type.
	extern const FName MetaDataKey;

	// One FName member of an action that names an object a data store holds.
	struct FNameSlot
	{
		FName PropertyName;
		FName NameType;
	};

	// The marked FName members of ActionStruct, those of its super structs included.
	TArray<FNameSlot> FindNameSlots(const UScriptStruct& ActionStruct);

	// The slots of FindNameSlots(ActionStruct) that Action shows as configured (see IsPropertyVisible).
	TArray<FNameSlot> FindUsedNameSlots(const UScriptStruct& ActionStruct, const Core::FSubsonicEventActionBase& Action);

	// The name PropertyName holds in the action at ActionMemory; NAME_None when ActionStruct has no such FName member.
	FName GetSlotName(const UScriptStruct& ActionStruct, const void* ActionMemory, FName PropertyName);

	// Writes Name to PropertyName in the action at ActionMemory. Does nothing when ActionStruct has no such FName member.
	void SetSlotName(const UScriptStruct& ActionStruct, void* ActionMemory, FName PropertyName, FName Name);

	// Sets each slot of FindNameSlots(ActionStruct), in order, to the matching entry of Names.
	void SetSlotNames(const UScriptStruct& ActionStruct, void* ActionMemory, TConstArrayView<FName> Names);

	// A name type as the user reads it: "AudioComponent" is "Audio Component".
	FText GetDisplayName(FName NameType);

	// The names of NameType that the actions of Definition's effective events author, in the order first met and
	// without repeats. Actions with no name set, or that hide it, author none.
	TArray<FName> CollectNames(const Core::FSubsonicEventCollectionDefinition& Definition, FName NameType);

	// The names CollectNames finds in Collection, ordered for listing: the editor's most recently used first.
	TArray<FName> GetNamesToOffer(const USubsonicEventCollection& Collection, FName NameType);

	// Records that Name was just used, so GetNamesToOffer lists it first.
	void NoteNameUsed(FName NameType, FName Name);

	// The names of PreviousAction that an action of NewStruct takes over, one per slot of FindNameSlots(NewStruct)
	// and NAME_None where nothing carries over. A slot takes the name of a previous slot of its type.
	TArray<FName> GetCarriedNames(const UScriptStruct& NewStruct, const TInstancedStruct<Core::FSubsonicEventActionBase>* PreviousAction);

	// Why Text cannot name new data, or empty text when nothing is wrong with it. Blank text names nothing yet is no
	// error, so it can be typed through. Creates no FName, as it runs for every keystroke.
	FText GetNameError(const FString& Text);

	// Reads Text as a name for new data: trimmed, and NAME_None when it is blank or GetNameError faults it.
	FName ParseName(const FString& Text);

	// Why Text cannot rename OldName, or empty text when nothing is wrong with it: GetNameError's faults, and a name
	// ExistingNames holds other than OldName itself in any case. Creates no FName, as it runs for every keystroke.
	FText GetRenameError(const FString& Text, FName OldName, TConstArrayView<FName> ExistingNames);

	// Sets NewName on every shown NameType member holding OldName, in any case, of the actions of Definition's own
	// events. Returns how many members it set.
	int32 RenameName(Core::FSubsonicEventCollectionDefinition& Definition, FName NameType, FName OldName, FName NewName);

	// RenameName on Collection's definition as one undoable edit that also refreshes the loaded collections referencing
	// Collection, and leads the recent names with NewName. Records nothing when no member held OldName. Returns how
	// many members it set.
	int32 RenameName(USubsonicEventCollection& Collection, FName NameType, FName OldName, FName NewName);

	/**
	 * Which names the user used most recently, per name type. Lives as long as the editor session and is shared by
	 * every open collection, so a name chosen in one collection leads the lists of the others.
	 */
	class FNameRecency
	{
	public:
		// Names remembered per name type; older ones fall off.
		static constexpr int32 MaxRecentNames = 64;

		// Moves Name to the front of NameType's recent names.
		void Touch(FName NameType, FName Name);

		// Orders Names with the recent ones first, most recent leading, and the rest alphabetically after them.
		void Sort(FName NameType, TArray<FName>& InOutNames) const;

	private:
		// Most recent first.
		TMap<FName, TArray<FName>> RecentNamesByType;
	};
} // namespace UE::Subsonic::Editor::NameTypes
