// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraph/Scripting/SceneGraphScriptingTags.h"

#include "Containers/VersePath.h"
#include "EntityEditorUtils/EntityVerseTagHolderWrapper.h"
#include "VerseTagTypeInfo.h"

namespace UE::SceneGraphScripting
{
	TArray<FVerseTagTypeInfo> GetStoredTags(const UE::SceneGraphEditorUIUtil::FEntityVerseTagHolderWrapper& TagHolder)
	{
		TArray<FVerseTagTypeInfo> StoredTags;
		TagHolder.GetValidTagTypeInfos(StoredTags);
		return StoredTags;
	}

	TArray<FString> GetStoredTagPaths(const UE::SceneGraphEditorUIUtil::FEntityVerseTagHolderWrapper& TagHolder)
	{
		TArray<FString> VersePaths;
		for (const FVerseTagTypeInfo& Tag : GetStoredTags(TagHolder))
		{
			VersePaths.AddUnique(Tag.GetTagVersePath().ToString());
		}
		return VersePaths;
	}
}
