// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/PanelWidget.h"
#include "Components/Widget.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Extensions/UIComponent.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"
#include "WidgetDescriptionTypes.generated.h"

/** Info for a single UI component attached to a widget instance. */
USTRUCT(BlueprintType)
struct FWidgetUIComponentInfo
{
	GENERATED_BODY()

	/** The component archetype instance. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	TObjectPtr<UUIComponent> Component = nullptr;

	/** Class path for this component. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	FSoftClassPath ComponentClassPath;
};

/** One {name, exported value} property pair, shared shape for Properties/SlotProperties. */
USTRUCT(BlueprintType)
struct FWidgetPropertyEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	FString PropertyName;

	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	FString ExportedValue;
};

/**
 * One widget's structured metadata from a DescribeWidget tree walk.
 *
 * Hierarchy context:
 *   - Parent set        -> widget was added as a child of this panel
 *   - NamedSlotHost set  -> widget is named slot content on this host
 *   - Both null          -> root widget, or content in a slot inherited from a parent class
 *   - bInherited true    -> defined in the C++ (or Blueprint) parent class, not user-created
 */
USTRUCT(BlueprintType)
struct FWidgetDescriptionEntry
{
	GENERATED_BODY()

	/** The widget instance. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	TObjectPtr<UWidget> Widget = nullptr;

	/** Parent panel widget. nullptr when this is the root widget or lives in a named slot (see NamedSlotHost). */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	TObjectPtr<UPanelWidget> Parent = nullptr;

	/** Class path for this widget. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	FSoftClassPath WidgetClassPath;

	/** Widget instance name. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	FName WidgetName;

	/** Whether this widget is exposed as a blueprint variable. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	bool bIsVariable = false;

	/** 0 at the walk's StartWidget; increases by one per level of descent (panel child or named slot content alike). */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	int32 Depth = 0;

	/** Set when this widget is the content placed in a named slot on this host; nullptr otherwise.
	 *  Also nullptr for content in a slot inherited from a parent class (the widget tree hosts it); the
	 *  Description line still carries its "# named-slot" tag. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	TObjectPtr<UWidget> NamedSlotHost = nullptr;

	/** True when this widget's name was already declared as a widget property on WidgetBlueprint's ParentClass. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	bool bInherited = false;

	/** UI components attached to this widget, in display order. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	TArray<FWidgetUIComponentInfo> UIComponents;

	/** This widget's own reflected properties. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	TArray<FWidgetPropertyEntry> Properties;

	/** The widget's Slot object's reflected properties (padding, alignment, anchors, ...). */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	TArray<FWidgetPropertyEntry> SlotProperties;
};

/** Return value of DescribeWidget. */
USTRUCT(BlueprintType)
struct FWidgetDescriptionResult
{
	GENERATED_BODY()

	/** Widgets found within StartWidget/MaxDepth's bound. Keep alphabetically first: output keys are sorted,
	 *  and this is the canary if Widgets gets cut. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	int32 AvailableWidgetCount = 0;

	/** Verbose per-property text tree; only populated when bIncludeFullDescription=true. Line [N] correlates 1:1 with Widgets[N]
	 *  (line breaks inside values are escaped as \n and \r, backslashes as \\).
	 *  Other value text is not escaped, so a value can imitate the line's own markers; read Widgets for
	 *  anything programmatic. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	FString Description;

	/** Flat walk-order list, regardless of bIncludeFullDescription. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetStaticAnalysis")
	TArray<FWidgetDescriptionEntry> Widgets;
};
