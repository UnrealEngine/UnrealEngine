// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "DataStorage/CommonTypes.h"
#include "LevelInstance/ILevelInstanceEditorModule.h"

#include "TedsLevelInstanceColumns.generated.h"

/**
 * Tag to identify a row with an LevelInstance actor that is being edited.
 */
USTRUCT(meta = (DisplayName = "Editing Level Instance"))
struct FLevelInstanceEditingColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	ILevelInstanceEditorModule::ELevelInstanceEditMode EditMode;
};