// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "Blueprint/UserWidget.h"
#include "Components/Widget.h"
#include "Components/PanelWidget.h"
#include "Components/PanelSlot.h"
#include "UMGToolSet.generated.h"

class UWidgetBlueprint;

// ============================================================================
// Structs
// ============================================================================

/**
 * Widget info with hierarchy pointers. Returned by all widget query and creation functions.
 * All TObjectPtr fields serialize as {"refPath": "..."} — pass them directly back to other functions.
 *
 * Reading properties:
 *   1. ObjectTools.list_properties(Widget) → get exact property names
 *   2. ObjectTools.get_properties(Widget, [names]) → read current values
 *   3. ObjectTools.set_properties(Widget, {name: value}) → write values
 * Do the same for the Slot pointer to set padding, alignment, anchors, etc.
 * Get property names via ObjectTools.list_properties — they vary per widget class.
 *
 * Hierarchy context:
 *   - Parent set        → widget was added as a child of this panel
 *   - NamedSlotHost set → widget is named slot content on this host
 *   - Both null         → root widget
 *   - bInherited true   → defined in the C++ parent class, not user-created
 */
USTRUCT(BlueprintType)
struct FUMGWidgetInfo
{
	GENERATED_BODY()

	/** The widget instance. Pass to AddWidget as parent, ObjectTools for properties. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UWidget> Widget = nullptr;

	/** Parent panel widget. nullptr when this is the root widget or when this widget lives in a named slot (check NamedSlotHost instead). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UPanelWidget> Parent = nullptr;

	/** Panel slot for this widget. Pass to ObjectTools to read/write slot properties (padding, alignment, anchors, etc.). nullptr for root widget. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UPanelSlot> Slot = nullptr;

	/** Named slot host. If set, this widget is named slot content — use SetNamedSlotContent with this host instead of AddWidget. Call GetNamedSlots to find the slot name. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UWidget> NamedSlotHost = nullptr;

	/** Class path for this widget. Pass directly to AddWidget or SetNamedSlotContent WidgetClass param. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FSoftClassPath WidgetClassPath;

	/** Widget instance name. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FName WidgetName;

	/** Whether this widget is exposed as a blueprint variable. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bIsVariable = false;

	/** True if this widget is inherited from the C++ parent class. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bInherited = false;
};

/** Named slot binding entry. Returned by GetNamedSlots. */
USTRUCT(BlueprintType)
struct FUMGNamedSlotEntry
{
	GENERATED_BODY()

	/** Slot name (e.g., "content", "header"). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FName SlotName;

	/** Host widget that owns the slot. nullptr = inherited from parent class. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UWidget> HostWidget = nullptr;

	/** Root widget placed in the slot. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UWidget> ContentWidget = nullptr;
};

/** Blueprint-level info. Part of FUMGWidgetTreeInfo returned by GetWidgets. */
USTRUCT(BlueprintType)
struct FUMGWidgetBlueprintInfo
{
	GENERATED_BODY()

	/** Parent class of this widget blueprint. Pass directly to CreateWidgetBlueprint's ParentClass param. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TSubclassOf<UUserWidget> ParentClass;

	/** Root widget class. Pass directly to CreateWidgetBlueprint's RootWidgetClass param. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TSubclassOf<UWidget> RootWidgetClass;

	/** Total widget count in the tree. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	int32 WidgetCount = 0;

	/** Number of inherited widgets (from C++ parent class). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	int32 InheritedWidgetCount = 0;

	/** Number of named slot bindings. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	int32 NamedSlotCount = 0;
};

/** Combined result from GetWidgets: blueprint info + full widget tree. */
USTRUCT(BlueprintType)
struct FUMGWidgetTreeInfo
{
	GENERATED_BODY()

	/** Blueprint-level info: parent class, root widget class, counts. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FUMGWidgetBlueprintInfo Info;

	/** All widgets in depth-first order. Parent pointer indicates hierarchy. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TArray<FUMGWidgetInfo> Widgets;
};

/** Widget class entry for ListWidgetClasses. */
USTRUCT(BlueprintType)
struct FUMGWidgetClassEntry
{
	GENERATED_BODY()

	/** The widget class. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TSubclassOf<UWidget> WidgetClass;

	/** Whether this class is a panel (can have children). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bIsPanel = false;
};

// ============================================================================
// Toolset
// ============================================================================

/**
 * UMG widget toolset for AI-driven widget creation and tree manipulation.
 *
 * IMPORTANT WORKFLOW — for every widget and slot returned by this toolset:
 *   1. Call ObjectTools.list_properties(widget) to discover exact property names.
 *   2. Call ObjectTools.get_properties(widget, [...]) with those exact names.
 *   3. Call ObjectTools.set_properties(widget, {...}) with those exact names.
 * Property names vary per widget class and CANNOT be guessed — list_properties is required.
 * Skipping step 1 causes set_properties to silently fail or set wrong properties.
 *
 * Returns UObject pointers — ToolsetRegistry serializes them as {"refPath": "..."} automatically.
 * Pass returned Widget, Slot, and Parent pointers directly to ObjectTools or back to this toolset.
 */
UCLASS(BlueprintType)
class UUMGToolSet : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	// ---- Creation ----

	/**
	 * Creates a new Widget Blueprint asset. Returns the blueprint or nullptr on failure.
	 * @param FolderPath Content folder path, e.g. "/Game/UI/Widgets".
	 * @param AssetName Name for the new blueprint asset.
	 * @param ParentClass The parent UUserWidget class. Get this from GetWidgetBlueprintInfo on the source blueprint.
	 * @param RootWidgetClass The root widget class. Get this from GetWidgets Info.RootWidgetClass. Pass null to use the inherited root from the parent class — required for blueprints with BindWidget properties on the parent.
	 */
	UFUNCTION(meta = (AICallable), Category = "UMG|Creation")
	static UWidgetBlueprint* CreateWidgetBlueprint(
		const FString& FolderPath,
		const FString& AssetName,
		TSubclassOf<UUserWidget> ParentClass,
		TSubclassOf<UWidget> RootWidgetClass = nullptr);

	/**
	 * Adds a widget to the tree at the specified position. Returns full widget info including Slot pointer.
	 * When ParentWidget is null and no root exists, the new widget becomes the root of the tree.
	 * When ParentWidget is null and a root exists, the widget is added as a child of the root.
	 * Use ObjectTools.list_properties on the returned Widget and Slot to get property names before calling set_properties.
	 * @param ParentWidget The panel widget to add to. Pass null to add to root, or to make this widget the root if the tree is empty.
	 * @param ChildIndex Position in parent's child list (0 = first child). -1 (default) appends to end.
	 */
	UFUNCTION(meta = (AICallable), Category = "UMG|Creation")
	static FUMGWidgetInfo AddWidget(
		UWidgetBlueprint* WidgetBlueprint,
		TSubclassOf<UWidget> WidgetClass,
		FName WidgetName,
		UWidget* ParentWidget = nullptr,
		int32 ChildIndex = -1);

	/** Sets content for a named slot. Returns full widget info including Slot pointer. */
	UFUNCTION(meta = (AICallable), Category = "UMG|Creation")
	static FUMGWidgetInfo SetNamedSlotContent(
		UWidgetBlueprint* WidgetBlueprint,
		UWidget* HostWidget,
		FName SlotName,
		TSubclassOf<UWidget> WidgetClass,
		FName WidgetName);

	// ---- Query ----

	/**
	 * Returns blueprint info and all widgets in depth-first order.
	 * Children within each parent are in their panel slot order — this is the hierarchy order shown in the designer.
	 * Info contains ParentClass and RootWidgetClass — pass directly to CreateWidgetBlueprint.
	 * Use ObjectTools.list_properties on each returned Widget and Slot to get property names before calling set_properties.
	 * @param WidgetBlueprint The widget blueprint asset (e.g. "/Game/UI/WBP_MyWidget"), excluding the "_C" suffix.
	 */
	UFUNCTION(meta = (AICallable), Category = "UMG|Query")
	static FUMGWidgetTreeInfo GetWidgets(UWidgetBlueprint* WidgetBlueprint);

	/** Returns named slot bindings (separate from tree hierarchy). */
	UFUNCTION(meta = (AICallable), Category = "UMG|Query")
	static TArray<FUMGNamedSlotEntry> GetNamedSlots(UWidgetBlueprint* WidgetBlueprint);

	/** Lists widget blueprints in a content folder. */
	UFUNCTION(meta = (AICallable), Category = "UMG|Query")
	static TArray<FSoftObjectPath> ListWidgetBlueprints(const FString& FolderPath);

	/** Lists available widget classes, optionally filtered by name substring. */
	UFUNCTION(meta = (AICallable), Category = "UMG|Query")
	static TArray<FUMGWidgetClassEntry> ListWidgetClasses(const FString& Filter = TEXT(""));

	// ---- Modification ----

	/**
	 * Moves a widget to a new parent panel at the specified position. Returns updated widget info with new Slot.
	 * @param ChildIndex Position in new parent's child list (0 = first child). -1 (default) appends to end.
	 */
	UFUNCTION(meta = (AICallable), Category = "UMG|Modification")
	static FUMGWidgetInfo MoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, UPanelWidget* NewParent, int32 ChildIndex = -1);

	/** Removes a widget and its children from the tree. */
	UFUNCTION(meta = (AICallable), Category = "UMG|Modification")
	static bool RemoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget);

	/** Renames a widget. Returns updated widget info or empty on failure. */
	UFUNCTION(meta = (AICallable), Category = "UMG|Modification")
	static FUMGWidgetInfo RenameWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, FName NewName);

	/** Sets the bIsVariable flag with GUID management. */
	UFUNCTION(meta = (AICallable), Category = "UMG|Modification")
	static bool SetWidgetAsVariable(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, bool bIsVariable);

	/** Reparents a widget blueprint to a new parent class. Returns the blueprint or nullptr. */
	UFUNCTION(meta = (AICallable), Category = "UMG|Modification")
	static UWidgetBlueprint* ReparentWidgetBlueprint(
		UWidgetBlueprint* WidgetBlueprint,
		TSubclassOf<UUserWidget> NewParentClass);

	// ---- Lifecycle ----

	/**
	 * Compiles a widget blueprint. Returns false with error details if compilation fails.
	 * Errors include missing BindWidget bindings, type mismatches, and graph errors.
	 * Call after all widgets and properties are set. Save separately via AssetTools.save_asset.
	 */
	UFUNCTION(meta = (AICallable), Category = "UMG|Lifecycle")
	static bool CompileWidgetBlueprint(UWidgetBlueprint* WidgetBlueprint);
};
