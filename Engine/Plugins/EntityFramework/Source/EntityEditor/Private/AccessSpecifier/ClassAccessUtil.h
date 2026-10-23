// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"

class UClass;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	enum class EAccessResult : uint8;
	enum class EVerseAccessVerb : uint8;
}

namespace UE::EntityEditor::AccessSpecifier
{
	/**
	 * Whether a Verse class picker opened in the scope identified by ScopeVersePathRow lists Class for Verb.
	 */
	bool CanPickClassFromScope(UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle ScopeVersePathRow, const UClass* Class, UE::Editor::DataStorage::EVerseAccessVerb Verb, UE::Editor::DataStorage::EAccessResult MinAccessLevel);
}
