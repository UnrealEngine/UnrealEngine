// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "WidgetDecoratorColumns.generated.h"

/**
 * Opt-in tag for widget rows whose hover state should be tracked. Adding it to a widget row wraps the
 * widget in a hover decorator, which keeps FTedsWidgetHoveredTag up to date on the row.
 */
USTRUCT(meta = (DisplayName = "Track Hover"))
struct FTedsTrackHoverTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Tag added onto widget rows while the mouse is over their widget. Only maintained for widget rows with FTedsTrackHoverTag.
 */
USTRUCT(meta = (DisplayName = "Is Hovered"))
struct FTedsWidgetHoveredTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
