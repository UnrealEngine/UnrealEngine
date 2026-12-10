// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateWidgetStyle.h"
#include "UObject/ObjectMacros.h"

#include "SlidingPanelAreaStyle.generated.h"

/**
 * Represents the appearance of an SSlidingPanelArea.
 */
USTRUCT(BlueprintType)
struct FSlidingPanelAreaStyle : public FSlateWidgetStyle
{
	GENERATED_USTRUCT_BODY()

	TEDSNAVIGATIONCONTEXT_API FSlidingPanelAreaStyle();
	virtual ~FSlidingPanelAreaStyle() override = default;

	TEDSNAVIGATIONCONTEXT_API virtual void GetResources(TArray<const FSlateBrush*>& OutBrushes) const override;

	static TEDSNAVIGATIONCONTEXT_API const FName TypeName;
	virtual const FName GetTypeName() const override
	{
		return TypeName;
	}

	static TEDSNAVIGATIONCONTEXT_API const FSlidingPanelAreaStyle& GetDefault();

	/** Drawn behind each panel so panels sliding over each other fully cover the panels beneath. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush PanelBrush;
	FSlidingPanelAreaStyle& SetPanelBrush(const FSlateBrush& InBrush)
	{
		PanelBrush = InBrush;
		return *this;
	}

	/**
	 * Drawn just left of each panel after the first, over the panel beneath it, and stretched to the shadow's width.
	 * Should be darkest along its right edge.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush PanelShadowBrush;
	FSlidingPanelAreaStyle& SetPanelShadowBrush(const FSlateBrush& InBrush)
	{
		PanelShadowBrush = InBrush;
		return *this;
	}

	/** Drawn along the resize zone under the mouse, and while resizing, to show which panel edge will move. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	FSlateBrush ResizeHighlightBrush;
	FSlidingPanelAreaStyle& SetResizeHighlightBrush(const FSlateBrush& InBrush)
	{
		ResizeHighlightBrush = InBrush;
		return *this;
	}

	/** Thickness of the resize highlight's bar along the edge and of its caps along the top and bottom. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	float ResizeHighlightThickness = 2.0f;
	FSlidingPanelAreaStyle& SetResizeHighlightThickness(float InThickness)
	{
		ResizeHighlightThickness = InThickness;
		return *this;
	}

	/**
	 * How far the resize highlight's caps extend over the panel being resized. Limited to the visible width of that
	 * panel.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	float ResizeHighlightCapLength = 80.0f;
	FSlidingPanelAreaStyle& SetResizeHighlightCapLength(float InLength)
	{
		ResizeHighlightCapLength = InLength;
		return *this;
	}

	/** Width of the shadow once a panel covers enough of the panel beneath it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	float CoveringShadowWidth = 48.0f;
	FSlidingPanelAreaStyle& SetCoveringShadowWidth(float InWidth)
	{
		CoveringShadowWidth = InWidth;
		return *this;
	}

	/**
	 * Width of the shadow while a panel sits beside the panel beneath it without covering it. The shadow grows toward
	 * CoveringShadowWidth as the panel slides over its neighbor.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance)
	float AlignedShadowWidth = 18.0f;
	FSlidingPanelAreaStyle& SetAlignedShadowWidth(float InWidth)
	{
		AlignedShadowWidth = InWidth;
		return *this;
	}

	void UnlinkColors()
	{
		PanelBrush.UnlinkColors();
		PanelShadowBrush.UnlinkColors();
		ResizeHighlightBrush.UnlinkColors();
	}
};
