// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class UObject;
class UTagRegistrationHandler;
struct FVerseTagNode;

/** Verse tag lookups for script-callable tools. On failure each raises a script error and returns null or false. */
namespace UE::VerseTagsEditor::Script
{
	VERSETAGSEDITOR_API UTagRegistrationHandler* GetTagRegistrationHandler();

	VERSETAGSEDITOR_API bool RequireTags(const TArray<FString>& VersePaths);

	/** The tag picker's root tags for a tag edited on Referencer. */
	VERSETAGSEDITOR_API bool GetSelectableRootTags(const UObject* Referencer, TArray<TSharedRef<FVerseTagNode>>& OutRootTags);

	/** Any registered tag, including those the picker hides. */
	VERSETAGSEDITOR_API TSharedPtr<FVerseTagNode> FindRegisteredTag(UTagRegistrationHandler& TagRegistrationHandler, const FString& VersePath);

	/**
	 * A tag among SelectableRootTags and their descendants. Scope ends the error message, e.g. "in the current level".
	 * With bRequireInstantiable, an abstract tag is refused too.
	 */
	VERSETAGSEDITOR_API TSharedPtr<FVerseTagNode> FindSelectableTag(TConstArrayView<TSharedRef<FVerseTagNode>> SelectableRootTags,
		const FString& VersePath, const FString& Scope, bool bRequireInstantiable);

	/**
	 * Whether the picker would let a user uncheck a tag that Owner only holds through its descendants: the tag must not be
	 * abstract, and must be selectable. Owner reads mid-sentence, e.g. "entity 'Path'".
	 */
	VERSETAGSEDITOR_API bool RequireUncheckableTag(TConstArrayView<TSharedRef<FVerseTagNode>> SelectableRootTags,
		const FVerseTagNode& TagNode, const FString& Owner);
}
