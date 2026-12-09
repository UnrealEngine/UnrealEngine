// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Styling/SlateColor.h"
#include "UObject/Object.h"

#include "DataflowRenderableTypeSettings.generated.h"

UCLASS(MinimalAPI)
class UDataflowRenderableTypeSettings : public UObject
{
	GENERATED_BODY()
public:
	DATAFLOWEDITOR_API static void RegisterSection(UClass* Class, FName Name, const FText& DisplayName, TConstArrayView<FName> Categories);

	/**
	 * Label to head this settings class with where the construction view panel shows several of
	 * them at once. Uses the DisplayName class metadata when a class sets one, otherwise derives
	 * a label from the class name with the Dataflow and RenderSettings affixes dropped.
	 */
	static FText GetSettingsDisplayName(const UClass* SettingsClass);

	/**
	 * Name of the bool property to surface as a toggle on the settings header, taken from the
	 * DataflowVisibilityProperty class metadata. Opt-in: NAME_None leaves the header without one.
	 */
	static FName GetVisibilityPropertyName(const UClass* SettingsClass);

	/**
	 * Accent the construction view panel heads this settings block with, to keep several of them
	 * apart at a glance. Override to pin a class to a chosen colour.
	 *
	 * By default a block takes the colour of the graph pin carrying the type it renders, so the
	 * panel and the graph agree and the user's own pin colours apply. Types with no registered pin
	 * colour fall back to spreading classes across the theme's accents by name.
	 */
	DATAFLOWEDITOR_API virtual FSlateColor GetAccentColor() const;

	/**
	 * Records which output type this block is currently presenting. Set by the construction scene
	 * as it gathers the settings to show, since one settings class can serve several renderable
	 * types and only the scene knows which one is on screen.
	 */
	void SetRenderedType(FName InRenderedType) { RenderedType = InRenderedType; }

private:
	FName RenderedType;
};

// Common types

UCLASS(MinimalAPI, AutoExpandCategories = "UVs")
class UDataflowUVsRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

public:
	/** return the overriden channel if enabled or the default passed to this method */
	int32 GetUVChannel(int32 DefaultChannel) const
	{
		return bOverrideUVchannel ? UVChannel : DefaultChannel;
	}

private:
	UPROPERTY(EditAnywhere, Category = "UVs", meta = (InlineEditConditionToggle))
	bool bOverrideUVchannel = false;

	/** UV channel to display if oiverride is enabled */
	UPROPERTY(EditAnywhere, Category = "UVs", meta = (UIMIn = 0, UIMax = 7, ClampMin = 0, ClampMax = 7, EditCondition = bOverrideUVchannel))
	int32 UVChannel = 0;
};
