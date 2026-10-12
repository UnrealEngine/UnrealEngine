// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "EntityEditorWidgetColumns.generated.h"

/**
 * Tag on an outliner / hierarchy viewer widget row, when present entity labels in that viewer hide their GUID suffix.
 */
USTRUCT(meta = (DisplayName = "Hide Entity GUIDs"))
struct FHideEntityGuidsTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
