// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Templates/SharedPointer.h"

struct FAssetReferenceFilterContext;
struct FVerseTagNode;

namespace UE::VerseTagsEditor
{
	/** Whether the tag picker shows Epic-internal tags. */
	VERSETAGSEDITOR_API bool ShouldShowEpicInternalTags();

	/** The root tags the tag picker offers in Context. Each one's descendants are offered too. Unsorted. */
	VERSETAGSEDITOR_API TArray<TSharedRef<FVerseTagNode>> GetSelectableRootTags(const FAssetReferenceFilterContext& Context);

	/** Searches Roots and their descendants. */
	VERSETAGSEDITOR_API TSharedPtr<FVerseTagNode> FindTagNodeByVersePath(TConstArrayView<TSharedRef<FVerseTagNode>> Roots, FStringView VersePath);

	/** The tag picker's order: by display name, ignoring case, then by Verse path. */
	VERSETAGSEDITOR_API void SortTagNodes(TArray<TSharedRef<FVerseTagNode>>& TagNodes);
}
