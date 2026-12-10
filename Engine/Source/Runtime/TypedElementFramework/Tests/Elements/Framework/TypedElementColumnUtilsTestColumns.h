// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The doc comments in this file are the test data for GetColumnDescription, which reads them back through the metadata
// the header tool generates. Changing their wording or their line breaks changes what the tests expect, and a comment
// placed directly above a column is picked up as that column's description whether it was meant as one or not.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "TypedElementColumnUtilsTestColumns.generated.h"

USTRUCT(meta = (DisplayName = "ColumnUtilsUndocumented"))
struct FTestColumnUtilsUndocumented final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

/** Fits on a single line. */
USTRUCT(meta = (DisplayName = "ColumnUtilsSingleLine"))
struct FTestColumnUtilsSingleLine final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

/**
 * Wrapped to the column limit of
 * the file it was written in.
 */
USTRUCT(meta = (DisplayName = "ColumnUtilsWrapped"))
struct FTestColumnUtilsWrapped final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

/**
 * The first paragraph.
 *
 * The second paragraph.
 */
USTRUCT(meta = (DisplayName = "ColumnUtilsParagraphs"))
struct FTestColumnUtilsParagraphs final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};
