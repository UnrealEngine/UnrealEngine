// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

#include "SubsonicDataStoreHandle.generated.h"

#define UE_API SUBSONICCORE_API

class UScriptStruct;
struct FPropertyBagPropertyDesc;

namespace UE::Subsonic
{
	struct FSubsonicParameterStore;
} // namespace UE::Subsonic

namespace UE::Subsonic::Core
{
	// Forward Declarations
	struct FSubsonicEventActionBase;

	/**
	 * An audio handle: an object a data store holds, such as one of its generator sources or sounds, as a
	 * collection declares it. The editor calls handles audio objects. A data store that holds such objects declares a
	 * child of this struct, its handle type, with the DisplayName the editor shows for it, and returns it from
	 * ISubsonicDataStoreInterface::GetAudioHandleType. The child's DefaultName metadata, such as "Source", is the name
	 * the editor suggests, numbered (Source_01), while a collection has no handle of the type. Its PluralName metadata,
	 * such as "Sources", names the Variables tab category that lists the type's handles; without it the category takes
	 * the DisplayName. It is read as localizable text in the UObjectPluralNames namespace, keyed by the type's path. The child adds no members: the editor copies a handle's value, as when renaming it, as this
	 * struct.
	 *
	 * A handle is a collection parameter whose type is the handle type, so events, loose parameters and handles share
	 * one namespace. Its entry is always Private, so no script writes it and no Blueprint node or Verse class offers
	 * it, and a cook keeps it anyway, with its tags (see FSubsonicParameterStore::IsKeptByCook), so a cooked collection
	 * still holds its handles and folds in its ancestors' at load, where ForEachAudioHandle finds them. It never shows
	 * among the Variables tab's parameters; the tab lists it under its handle type instead. The parameter's name is the
	 * key the data store holds the object under, and the entry's value carries the handle's tags and, in the editor,
	 * its description.
	 *
	 * An action addresses an object with a member of the handle type marked NoBinding. The member binds to the handle's
	 * entry and the action reads the handle's name with FSubsonicEventActionBase::GetAudioHandleName; the member's own
	 * value is never read. The editor adds an entry when an action first binds its handle and removes it when the last
	 * action binding it goes (see FSubsonicEventCollectionDefinition::SyncAudioHandles).
	 *
	 * A collection inherits its ancestors' handles as they declare them, and only the collection declaring a handle
	 * renames it or edits its tags and description. A handle is declared once across a collection's inheritance:
	 * validation reports a name that two of its collections each declare as a handle.
	 */
	USTRUCT(MinimalAPI, meta = (Hidden))
	struct FDataStoreHandle
	{
		GENERATED_BODY()

		// Free-form labels, unique and sorted (see DataStoreNames::NormalizeTags), for addressing several handles at once.
		UPROPERTY()
		TArray<FName> Tags;

#if WITH_EDITORONLY_DATA
		// What the handle is for, which the editor shows wherever it shows the handle.
		UPROPERTY()
		FText Description;
#endif // WITH_EDITORONLY_DATA
	};

	namespace DataStoreNames
	{
		// Whether Struct is a handle type: a child of FDataStoreHandle, and not that base itself.
		UE_API bool IsAudioHandleType(const UScriptStruct* Struct);

		// The handle type of a parameter entry, or null when the entry is not a handle.
		UE_API const UScriptStruct* GetAudioHandleType(const FPropertyBagPropertyDesc& Desc);

		// Whether a parameter entry is a handle.
		UE_API bool IsAudioHandleParameter(const FPropertyBagPropertyDesc& Desc);

		// Removes repeated tags and None, and sorts the rest, the order every writer of Tags keeps.
		UE_API void NormalizeTags(TArray<FName>& InOutTags);

		// The handle the entry Desc of Store holds, or null when the entry is not a handle.
		UE_API const FDataStoreHandle* FindAudioHandle(const FSubsonicParameterStore& Store, const FPropertyBagPropertyDesc& Desc);

		// Adds every tag the handles of Store carry to InOutTags, each once.
		UE_API void AppendAudioHandleTags(const FSubsonicParameterStore& Store, TArray<FName>& InOutTags);

#if WITH_EDITOR
		// A member of an action whose type is a handle type.
		struct FAudioHandleSlot
		{
			// The member's action-relative path (see BindingUtils::MakePathName), which its handle binds under.
			FName MemberPath;

			const UScriptStruct* HandleType = nullptr;
		};

		// The handle members of ActionStruct, those of its super structs and nested structs included.
		UE_INTERNAL UE_API TArray<FAudioHandleSlot> FindAudioHandleSlots(const UScriptStruct& ActionStruct);

		// The slots of FindAudioHandleSlots(ActionStruct) that Action shows (see FSubsonicEventActionBase::IsPropertyVisible,
		// asked about the top-level member a slot lies in). A hidden slot addresses nothing, and SyncAudioHandles clears its binding.
		UE_INTERNAL UE_API TArray<FAudioHandleSlot> FindUsedAudioHandleSlots(const UScriptStruct& ActionStruct, const FSubsonicEventActionBase& Action);
#endif // WITH_EDITOR
	} // namespace DataStoreNames
} // namespace UE::Subsonic::Core

#undef UE_API // SUBSONICCORE_API
