// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

#include "TypedElementVisibilityColumns.generated.h"

/**
 * VisibleInEditor column that signifies whether or not this row's object should be visible in view ports
 */
USTRUCT(meta = (DisplayName = "Visibility"))
struct FVisibleInEditorColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

public:
	UPROPERTY()
	bool bIsVisibleInEditor = true;
};

/**
 * Tag added to rows for a frame when their visibility value changes. 
 * This tag is required to be added for any changes you make to the TEDS column to be propagated back to the world, and is then removed at the end
 * of the frame.
 */
USTRUCT(meta = (DisplayName = "Visibility Changed"))
struct FVisibilityChangedTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};