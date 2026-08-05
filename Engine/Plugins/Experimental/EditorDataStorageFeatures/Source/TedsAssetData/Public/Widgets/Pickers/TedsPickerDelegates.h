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

	// Lets a hosting context append its own entries to a picker's View Options gear menu.
	DECLARE_DELEGATE_OneParam(FOnExtendViewOptionsMenu, FMenuBuilder&);
} // namespace UE::Editor::AssetData
