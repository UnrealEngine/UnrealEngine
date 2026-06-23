// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "CrashDiagnosticsToolsetTestColumns.generated.h"

/**
 * Marks a pre-existing crash row masked by MaskExistingRealCrashes.
 * bAddedEnsureTag is true when this code added FEditorCrashIsEnsureTag and unmasking should remove it.
 * Test-created rows do not carry this column.
 */
USTRUCT()
struct FCrashDiagnosticsToolsetTestMaskColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	bool bAddedEnsureTag = false;
};

/** Marks a crash row created by a test so UnmaskExistingRealCrashes can find and delete it. */
USTRUCT()
struct FCrashDiagnosticsToolsetTestCreatedTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
