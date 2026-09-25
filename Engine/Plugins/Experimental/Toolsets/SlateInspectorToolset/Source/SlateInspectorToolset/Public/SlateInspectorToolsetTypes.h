// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Input/Events.h"
#include "UObject/ObjectMacros.h"

#include "SlateInspectorToolsetTypes.generated.h"

/** Modifier keys held during an input simulation (click, drag, etc.). */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetModifierKeys
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	bool bShift = false;

	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	bool bCtrl = false;

	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	bool bAlt = false;

	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	bool bCmd = false;

	/** Convert to Slate's FModifierKeysState. */
	FModifierKeysState ToModifierKeysState() const
	{
		return FModifierKeysState(bShift, bShift, bCtrl, bCtrl, bAlt, bAlt, bCmd, bCmd, false);
	}
};

/**
 * A point inside a widget in normalized coordinates, where (0.5, 0.5) is the center.
 * Both coordinates must be in [0, 1]; values outside are refused rather than clamped.
 * 0 and 1 aim half a pixel inside the widget's edges, so they never land on a neighbor.
 */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetNormalizedPoint
{
	GENERATED_BODY()

	/** 0 = left edge, 0.5 = center, 1 = right edge. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	float X = 0.5f;

	/** 0 = top edge, 0.5 = center, 1 = bottom edge. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	float Y = 0.5f;
};

/** Options for USlateInspectorToolset::Click. */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetClickParams
{
	GENERATED_BODY()

	/** "left", "right", or "middle". */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FString Button = TEXT("left");

	/** True for double-click. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	bool bDoubleClick = false;

	/** Modifier keys held during the click. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FSlateInspectorToolsetModifierKeys Modifiers;

	/** Where in the widget to click. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FSlateInspectorToolsetNormalizedPoint Position;
};

/** Options for USlateInspectorToolset::Hover. */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetHoverParams
{
	GENERATED_BODY()

	/** Where in the widget to hover. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FSlateInspectorToolsetNormalizedPoint Position;
};

/** Options for USlateInspectorToolset::HitTest. */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetHitTestParams
{
	GENERATED_BODY()

	/** Point to test when Grid is 1. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FSlateInspectorToolsetNormalizedPoint Position;

	/** Sample an N x N lattice inset in the widget instead of the single Position. Clamped to 1..16. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	int32 Grid = 1;
};

/** Options for USlateInspectorToolset::Scroll. */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetScrollParams
{
	GENERATED_BODY()

	/** Wheel notches. Positive scrolls up / zooms in, negative down / out. 0 is refused; the magnitude is clamped to 100. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	int32 Ticks = -3;

	/** Modifier keys held during the scroll (Ctrl+wheel is zoom in many panels). */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FSlateInspectorToolsetModifierKeys Modifiers;

	/** Where in the widget to scroll. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FSlateInspectorToolsetNormalizedPoint Position;
};

/** Options for USlateInspectorToolset::Drag. */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetDragParams
{
	GENERATED_BODY()

	/** Modifier keys held during the drag. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FSlateInspectorToolsetModifierKeys Modifiers;

	/** Where in the source widget to press. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FSlateInspectorToolsetNormalizedPoint StartPosition;

	/** Where in the target widget to drop, e.g. Y = 0.1 to drop against its top edge. Ignored when EndRef is empty. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FSlateInspectorToolsetNormalizedPoint EndPosition;

	/** Extra screen pixels added to the drop point, positive = right. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	float MoveByX = 0.f;

	/** Extra screen pixels added to the drop point, positive = down. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	float MoveByY = 0.f;
};
