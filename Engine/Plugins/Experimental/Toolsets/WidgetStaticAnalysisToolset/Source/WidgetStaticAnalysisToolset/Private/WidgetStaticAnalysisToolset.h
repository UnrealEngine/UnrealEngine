// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/PanelWidget.h"
#include "Components/Widget.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Extensions/UIComponent.h"
#include "Templates/SubclassOf.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"
#include "WidgetDescriptionTypes.h"
#include "WidgetStaticAnalysisTypes.h"
#include "WidgetStaticAnalysisToolset.generated.h"

class UWidgetBlueprint;
class UMVVMViewModelBase;

/**
 * AI assistant static-analysis tools over UMG widgets: widget tree descriptions, property override
 * tracing, and binding/event/delegate connection maps.
 * Load this when analyzing existing UMG / Widget Blueprint (UserWidget-based) UI assets.
 */
UCLASS(BlueprintType)
class UWidgetStaticAnalysisToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Full structured description of every widget in the tree (or the subtree rooted at StartWidget).
	 *
	 * Values are the designer-time state stored in the asset. Anything set at runtime (for example a
	 * Blueprint graph changing a slot through SlotAsCanvasSlot, or style state that is not a
	 * UPROPERTY) does not appear; use TraceWidgetPropertyOverrides for graph writes.
	 *
	 * ComposedColors reports the composed pre-display **linear** tint only -- never a display-space
	 * value, and never for URichTextBlock/CommonRichTextBlock (a fundamentally different
	 * per-inline-tag-run model, excluded from v1 coverage). It does not model the contrast setting,
	 * DisplayGamma, retainer boxes, Button's DisabledEffect, or widget animations.
	 *
	 * @param WidgetBlueprint          The WBP asset.
	 * @param StartWidget              Root of the description; nullptr describes the whole tree.
	 * @param MaxDepth                 -1 = no limit; 0 = StartWidget only; N = N levels.
	 * @param PropertyNameFilter       Substring match against property name; TEXT("") matches every property.
	 * @param bSkipDefaultValues       When true (default), a property whose value matches the class default is excluded.
	 * @param bIncludeFullDescription  When true, populates Description (verbose per-property text); defaults to false.
	 * @param bIncludeComposedColors   When true, populates each entry's ComposedColors; defaults to false.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read", PythonCallable), Category = "WidgetStaticAnalysis|Description")
	static FWidgetDescriptionResult DescribeWidget(
		const UWidgetBlueprint* WidgetBlueprint,
		const UWidget* StartWidget = nullptr,
		int32 MaxDepth = -1,
		const FString& PropertyNameFilter = TEXT(""),
		bool bSkipDefaultValues = true,
		bool bIncludeFullDescription = false,
		bool bIncludeComposedColors = false);

	/**
	 * Returns the maximum depth of the widget tree. Depth: root with no children = 0; root + children = 1; etc.
	 *
	 * @return Depth as int32; -1 on error or when the tree has no root widget.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read", PythonCallable), Category = "WidgetStaticAnalysis|Description")
	static int32 GetWidgetTreeDepth(
		const UWidgetBlueprint* WidgetBlueprint,
		const UWidget* StartWidget = nullptr);

	/**
	  * Traces every statically-discoverable write to a widget property across the whole tree, merging
	  * Blueprint-graph writes with static origins (class defaults, archetype overrides, bindings).
	  * Results are grouped per (widget, property) pair.
	  *
	  * The highest-Order Applied entry is the Winner; earlier entries are Redundant, later ones Conflict.
	  * With no Applied entry, the highest-Order entry is an uncertain best guess and all are Conflict.
	 *
	 * @param WidgetBlueprint     The WBP asset.
	 * @param PropertyNameFilter  Exact match against a property name. Empty traces every property
	 *                            with at least one write or archetype override.
	 * @param WidgetNameFilter    Exact match against a widget name. Empty traces every widget.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read", PythonCallable), Category = "WidgetStaticAnalysis|PropertyTracer")
	static FWidgetPropertyOverrideResult TraceWidgetPropertyOverrides(
		const UWidgetBlueprint* WidgetBlueprint,
		const FString& PropertyNameFilter = TEXT(""),
		const FString& WidgetNameFilter = TEXT(""));

	/**
	 * Maps every connection on WidgetBlueprint (MVVM field bindings, event bindings, delegates, and
	 * legacy property bindings) into one pre-sorted checklist, Unconnected/Misconfigured rows first.
	 * Misconfigured only applies to VMFieldBinding rows: Fixable if a conversion function can bridge
	 * the types, Unbridgeable if none is allowlisted.
	 *
	 * @param WidgetBlueprint  The WBP asset.
	 * @param ScopeFilter      Case-insensitive substring match against the row's Kind name (e.g.
	 *                         "VM", "Event", "Delegate", "Legacy"). Empty matches every kind.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read", PythonCallable), Category = "WidgetStaticAnalysis|ConnectionMap")
	static FWidgetConnectionMapResult GetWidgetConnectionMap(
		const UWidgetBlueprint* WidgetBlueprint,
		const FString& ScopeFilter = TEXT(""));

	/**
	 * Reverse-searches every Widget Blueprint whose MVVM View references ViewModelClass, and returns
	 * each one's own connection map grouped per widget. Each widget's rows are narrowed to just the
	 * VMFieldBinding bindings to that exact ViewModelClass; call GetWidgetConnectionMap directly for
	 * a widget's whole map. Native (non-Blueprint) ViewModel classes never surface here, since they
	 * have no on-disk package identity for the reverse search to find.
	 *
	 * @param ViewModelClass  The ViewModel class to search for.
	 * @param ScopeFilter     Same substring-match semantics as GetWidgetConnectionMap's ScopeFilter.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read", PythonCallable), Category = "WidgetStaticAnalysis|ConnectionMap")
	static FViewModelConnectionMapResult GetViewModelConnectionMap(
		TSubclassOf<UMVVMViewModelBase> ViewModelClass,
		const FString& ScopeFilter = TEXT(""));
};
