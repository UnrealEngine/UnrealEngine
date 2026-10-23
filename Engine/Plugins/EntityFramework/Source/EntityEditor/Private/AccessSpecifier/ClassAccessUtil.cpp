// Copyright Epic Games, Inc. All Rights Reserved.

#include "AccessSpecifier/ClassAccessUtil.h"

#include "IVerseAccessSpecifierProvider.h"
#include "SceneGraphEditorUtil.h"
#include "UObject/Class.h"

namespace UE::EntityEditor::AccessSpecifier
{
	bool CanPickClassFromScope(UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle ScopeVersePathRow, const UClass* Class, UE::Editor::DataStorage::EVerseAccessVerb Verb, UE::Editor::DataStorage::EAccessResult MinAccessLevel)
	{
		if (Class == nullptr || Class->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown | CLASS_Deprecated))
		{
			return false;
		}

		if (Verb == UE::Editor::DataStorage::EVerseAccessVerb::Read)
		{
			return SceneGraphEditorUtil::CanReadClassFromScope(Storage, ScopeVersePathRow, Class, MinAccessLevel);
		}

		// Rejects abstract and interface classes even when the access provider fails open, which it does without a provider, an
		// enforcing CVar or a mapped Verse path for the class.
		if (!SceneGraphEditorUtil::IsVerseClassConstructible(Class))
		{
			return false;
		}

		return SceneGraphEditorUtil::CanConstructClassFromScope(Storage, ScopeVersePathRow, Class, MinAccessLevel);
	}
}
