// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

struct FVerseTagTypeInfo;

namespace UE::VerseTagsEditorUIUtil
{
	class IVerseTagHolder;

	/** Copy and paste of tag properties as a list of tag types, applied through the tag holders. */
	namespace Clipboard
	{
		/** Clipboard text for a list of tag types, "(Tags=(...))". An empty list exports as an empty envelope. */
		VERSETAGSEDITOR_API FString ExportTagTypes(TConstArrayView<FVerseTagTypeInfo> TagTypes);

		/**
		 * True when Text is one exported tag property: the output of ExportTagTypes or the details-panel export of a
		 * tag_type_info, tag_type_info_container or tag_instance_container. OutTagTypes receives the instantiable tag types
		 * it names, OutDroppedPaths the object paths that named anything else.
		 */
		VERSETAGSEDITOR_API bool ParseTagTypes(const FString& Text, TArray<FVerseTagTypeInfo>& OutTagTypes, TArray<FString>* OutDroppedPaths = nullptr);

		/** Copies the tag types of the first valid holder to the clipboard, an empty list included. */
		VERSETAGSEDITOR_API void CopyTagTypes(TConstArrayView<TSharedPtr<IVerseTagHolder>> TagHolders);

		/**
		 * True when the clipboard holds one exported tag property naming at least one tag type and at most MaxTagTypes,
		 * INDEX_NONE for no limit. Holders that store a single tag pass 1.
		 */
		VERSETAGSEDITOR_API bool CanPasteTagTypes(int32 MaxTagTypes = INDEX_NONE);

		/**
		 * Adds the clipboard's tag types to every holder inside one transaction, keeping the tags already there.
		 * Returns false, changing nothing, when CanPasteTagTypes(MaxTagTypes) is false.
		 */
		VERSETAGSEDITOR_API bool PasteTagTypes(TConstArrayView<TSharedPtr<IVerseTagHolder>> TagHolders, int32 MaxTagTypes = INDEX_NONE);

		/** The clipboard paste applied to Text instead of the clipboard contents. */
		VERSETAGSEDITOR_API bool PasteTagTypes(TConstArrayView<TSharedPtr<IVerseTagHolder>> TagHolders, const FString& Text, int32 MaxTagTypes = INDEX_NONE);
	}
}
