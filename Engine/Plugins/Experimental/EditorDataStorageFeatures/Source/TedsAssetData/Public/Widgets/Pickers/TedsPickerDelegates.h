// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "Delegates/Delegate.h"
#include "Types/SlateEnums.h"

class FMenuBuilder;

namespace UE::Editor::AssetData
{
	// Fired when a picker's selection changes.
	// Each picker documents which row it reports.
	DECLARE_DELEGATE_TwoParams(FOnSelectionChanged, DataStorage::RowHandle, ESelectInfo::Type);

	// Asked once per row to filter a picker's results: return true to filter the row out, false to list it.
	DECLARE_DELEGATE_RetVal_OneParam(bool, FOnShouldFilterRow, DataStorage::RowHandle);

	// Lets a hosting context append its own entries to a picker's View Options gear menu.
	DECLARE_DELEGATE_OneParam(FOnExtendViewOptionsMenu, FMenuBuilder&);
} // namespace UE::Editor::AssetData
