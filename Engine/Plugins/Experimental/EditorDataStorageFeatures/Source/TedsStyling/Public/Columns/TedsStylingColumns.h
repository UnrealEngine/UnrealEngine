// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Fonts/SlateFontInfo.h"
#include "Styling/SlateWidgetStyle.h"

#include "TedsStylingColumns.generated.h"

/**
 * Dynamic column for stylesets (e.g FSlateStyleSetTag("CoreStyle")
 */
USTRUCT(meta=(EditorDataStorage_DynamicColumnTemplate))
struct FSlateStyleSetTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
	
	struct EditorDataStorage_DynamicColumnTemplate{};
};

/**
 * Storing styleset as both a dynamic column and a regular column right now for two way lookup
 */
USTRUCT()
struct FSlateStyleSetColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	UPROPERTY(meta = (Searchable))
	FName StyleSetName;
};


/**
 * Path to style resource on disk
 */
USTRUCT(meta = (DisplayName = "Style Path"))
struct FSlateStylePathColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Searchable))
	FName StylePath;
};

/**
 * Stored size of an Icon
 */
USTRUCT(meta = (DisplayName = "Icon Size"))
struct FIconSizeColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Searchable, IgnoreForMemberInitializationTest))
	FVector2D IconSize;
};

/**
 * Tag on rows that are part of a stylesheet
 */
USTRUCT(meta=(EditorDataStorage_DynamicColumnTemplate))
struct FSlateStyleTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
	
	struct EditorDataStorage_DynamicColumnTemplate{};
};

/**
 * Tag on rows that are a default color
 */
USTRUCT()
struct FStyleColorTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Column containing font info for font styles
 */
USTRUCT(meta = (DisplayName = "Slate Font"))
struct FSlateFontColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FSlateFontInfo FontInfo;
};

/**
 * Dynamic column for widget styles (e.g FSlateWidgetStyleColumn("ButtonStyle")
 */
USTRUCT(meta=(EditorDataStorage_DynamicColumnTemplate))
struct FSlateWidgetStyleColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	const FSlateWidgetStyle* WidgetStyle;
	
	struct EditorDataStorage_DynamicColumnTemplate{};
};