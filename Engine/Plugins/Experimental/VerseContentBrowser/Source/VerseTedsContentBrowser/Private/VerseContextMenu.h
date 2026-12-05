// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"

class FMenuBuilder;
namespace UE::Editor::DataStorage { class ICoreProvider; }

namespace VerseContentBrowser
{
	/**
	 * Adds the entries of the right-click menu of the selected Verse path rows. Returns false, with no entry added, when no
	 * selected row has a Verse path, such as the root
	 */
	bool FillContextMenu(
		FMenuBuilder& MenuBuilder,
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<UE::Editor::DataStorage::RowHandle> SelectedRows);

	/** Returns the text which Copy Verse Path copies: the Verse path of each row which has one, other than the root, one per line */
	FString GetVersePathsText(UE::Editor::DataStorage::ICoreProvider& Storage, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows);
} // namespace VerseContentBrowser
