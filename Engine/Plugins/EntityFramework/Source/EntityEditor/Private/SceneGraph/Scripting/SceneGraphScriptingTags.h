// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

struct FVerseTagTypeInfo;

namespace UE::SceneGraphEditorUIUtil
{
	class FEntityVerseTagHolderWrapper;
}

/** Verse tags stored on entities. */
namespace UE::SceneGraphScripting
{
	/** The tags stored on the entity, without the ancestors they imply. Entries whose tag is no longer registered are skipped. */
	TArray<FVerseTagTypeInfo> GetStoredTags(const UE::SceneGraphEditorUIUtil::FEntityVerseTagHolderWrapper& TagHolder);

	/** GetStoredTags as Verse paths. */
	TArray<FString> GetStoredTagPaths(const UE::SceneGraphEditorUIUtil::FEntityVerseTagHolderWrapper& TagHolder);
}
