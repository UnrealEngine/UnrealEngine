// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "Blueprint/UserWidget.h"
#include "Components/Widget.h"
#include "Components/PanelWidget.h"
#include "Components/PanelSlot.h"
#include "Extensions/UIComponent.h"
#include "UMGToolSet.generated.h"

class UWidgetBlueprint;

// ============================================================================
// Structs
// ============================================================================

/** Info for a single UI component attached to a widget instance. */
USTRUCT(BlueprintType)
struct FUMGUIComponentInfo
{
	GENERATED_BODY()

	/** The component archetype instance. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UUIComponent> Component = nullptr;

	/** Class path for this component. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FSoftClassPath ComponentClassPath;
};

/**
 * Widget info with hierarchy pointers. Returned by all widget query and creation functions.
 *
 * Hierarchy context:
 *   - Parent set        -> widget was added as a child of this panel
 *   - NamedSlotHost set -> widget is named slot content on this host
 *   - Both null         -> root widget
 *   - bInherited true   -> defined in the C++ parent class, not user-created
 */
USTRUCT(BlueprintType)
struct FUMGWidgetInfo
{
	GENERATED_BODY()

	/** The widget instance. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UWidget> Widget = nullptr;

	/** Parent panel widget. nullptr when this is the root widget or lives in a named slot (see NamedSlotHost). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UPanelWidget> Parent = nullptr;

	/** Panel slot for this widget, carrying its layout (padding, alignment, anchors). nullptr for the root widget. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UPanelSlot> Slot = nullptr;

	/** Named slot host. Set when this widget is the content placed in a named slot on this host. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UWidget> NamedSlotHost = nullptr;

	/** Class path for this widget. */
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

	/** UI components attached to this widget, in display order. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TArray<FUMGUIComponentInfo> UIComponents;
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

	/** Parent class of this widget blueprint. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TSubclassOf<UUserWidget> ParentClass;

	/** Root widget class. */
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

/** Return value of GetWidgetDescription. */
USTRUCT(BlueprintType)
struct FUMGWidgetDescriptionResult
{
	GENERATED_BODY()

	/** Human-readable tree. Each line is prefixed [N] where N is the 0-based index into Widgets. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString Description;

	/** Flat walk-order list. result.Widgets[N] corresponds to line [N] in Description. Same entries as GetWidgets. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TArray<FUMGWidgetInfo> Widgets;
};

/** Widget class entry for ListWidgetClasses and GetWidgetClassInfo. */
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

	/** Category for this widget class. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FText Category;

	/** Description for this widget class that may contain more information on how the Widget is used and when to use it. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FText Description;
};

/** One UMG property paired with the precise effect it has on navigation/focus, sourced from the property's own comment. */
USTRUCT(BlueprintType)
struct FUMGNavigationRelatedProperty
{
	GENERATED_BODY()

	/** Property name on the widget class, e.g. "bIsFocusable". */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString Name;

	/** What this property does for navigation/focus, sourced from the property's own doc comment (ToolTip metadata). Empty if the property could not be resolved on the class. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString Effect;
};

/**
 * Structured navigation/focus documentation for a container widget class. Returned by GetContainerWidgetNavigationDoc.
 *
 * Values are sourced from UCLASS meta keys (Navigation*): 
 * the text field ChildFocusPolicy reflects data on how children are focused and navigated (will be overriden if both a child and a parent class define it).
 * the text field Notes concatenates specific information from the inheritence chain, and
 * RelatedProperties unions the property-name lists declared at every level. This way
 * a leaf class (e.g. UTileView) also reports the navigation-relevant data declared by its bases.
 * bDocumented is true when at least one Navigation* key is present on the class or any ancestor up to UWidget.
 */
USTRUCT(BlueprintType)
struct FUMGNavigationDoc
{
	GENERATED_BODY()

	/** The widget class this doc describes. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TSubclassOf<UWidget> WidgetClass;

	/** True if any Navigation* meta key resolved (on this class or an ancestor). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bDocumented = false;

	/** How descendant focus is handled (pass-through, scroll-into-view, active-child gating, etc.). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString ChildFocusPolicy;

	/** Per-property breakdown of how each navigation-relevant property changes behavior. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TArray<FUMGNavigationRelatedProperty> RelatedProperties;

	/** Free-form notes (markdown), including common gotchas that cause focus/navigation bugs. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FString Notes;
};

/**
 * One member (property or function) on the old widget class that has no compatible counterpart
 * on the new class, paired with a human-readable explanation: "no member of that name on the new
 * class" vs "name exists but the type/signature is incompatible".
 */
USTRUCT(BlueprintType)
struct FWidgetUnmatchedMember
{
	GENERATED_BODY()

	/** Name of the member on the old class. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FName Name;

	/** Reason this member couldn't be matched on the new class (missing name or type/signature mismatch). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FText Reason;
};

/**
 * Result of ReplaceWidgetWithTemplate. Carries success/error state plus the lists of public
 * members on the old widget that don't have a compatible counterpart on the new widget class.
 * Each list is split into "still referenced in the outer blueprint" (BP graphs, bindings,
 * animation property tracks, extension bindings) and the broader "all unmatched" set so
 * callers can warn the user about references that will dangle. Every entry carries the
 * per-member reason.
 */
USTRUCT(BlueprintType)
struct FWidgetReplacementReport
{
	GENERATED_BODY()

	/** True if the replacement was performed. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bSuccess = false;

	/** List of referenced properties/functions that are missing from the new class. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FText MissingReferencesWarning;

	/** Blueprint-visible properties on the old class that are missing or type-incompatible on the new class, with per-member reasons. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TArray<FWidgetUnmatchedMember> UnmatchedProperties;

	/** Subset of UnmatchedProperties that the outer blueprint references through this widget (graphs, bindings, animation property tracks). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TArray<FWidgetUnmatchedMember> UnmatchedReferencedProperties;

	/** BlueprintCallable / BlueprintEvent functions and multicast delegates on the old class that are missing or signature-incompatible on the new class, with per-member reasons. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TArray<FWidgetUnmatchedMember> UnmatchedFunctions;

	/** Subset of UnmatchedFunctions that the outer blueprint's graphs currently reference through this widget. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TArray<FWidgetUnmatchedMember> UnmatchedReferencedFunctions;
};

// ============================================================================
// Toolset
// ============================================================================

/**
 * Creates and edits UMG Widget Blueprints: builds and rearranges the widget tree,
 * manages named slots and UI components, wraps and replaces widgets, and compiles.
 * Load this when working with UMG / Widget Blueprint (UserWidget-based) UI assets.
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
	 * @param ParentClass The parent UUserWidget class.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Creation")
	static UWidgetBlueprint* CreateWidgetBlueprint(const FString& FolderPath, const FString& AssetName, TSubclassOf<UUserWidget> ParentClass);

	/**
	 * Adds a widget to the tree at the specified position.
	 * When ParentWidget is null and no root exists, the new widget becomes the root of the tree.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param WidgetClass The widget class to instantiate.
	 * @param WidgetDisplayName Display name for the new widget instance.
	 * @param ParentWidget The panel widget to add to. Pass null to add to root, or to make this widget the root if the tree is empty.
	 * @param ChildIndex Position in parent's child list (0 = first child). -1 (default) appends to end.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Creation")
	static FUMGWidgetInfo AddWidget(UWidgetBlueprint* WidgetBlueprint, TSubclassOf<UWidget> WidgetClass, const FString& WidgetDisplayName, UWidget* ParentWidget = nullptr, int32 ChildIndex = -1);

	/**
	 * Moves or adds content for a named slot. Use this to set new widget based on WidgetClass or attempt to find a widget in a tree by WidgetName.
	 * Returns full widget info including Slot pointer.
	 * The named slot must already exist. For an inherited slot (HostWidget null) the
	 * slot must be declared by a parent class; otherwise the slot must be one the HostWidget exposes. Fails otherwise.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param SlotName Name of the slot to fill (e.g., "content", "header").
	 * @param WidgetClass The widget class to place in the slot.
	 * @param WidgetName Name to find or create the new widget instance with.
	 * @param HostWidget The widget instance that owns the named slot, or null if it's an inherited namedslot.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Creation")
	static FUMGWidgetInfo SetNamedSlotContent(UWidgetBlueprint* WidgetBlueprint, FName SlotName, TSubclassOf<UWidget> WidgetClass, FName WidgetName, UWidget* HostWidget = nullptr);

	// ---- Query ----

	/**
	 * Returns blueprint info and all widgets in depth-first order.
	 * Children within each parent are in their panel slot order - the hierarchy order shown in the designer.
	 * @param WidgetBlueprint The widget blueprint asset (e.g. "/Game/UI/WBP_MyWidget"), excluding the "_C" suffix.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	static FUMGWidgetTreeInfo GetWidgets(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Returns available named slots and their content, if any (separate from tree hierarchy).
	 * @param WidgetBlueprint The widget blueprint to query.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	static TArray<FUMGNamedSlotEntry> GetNamedSlots(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Lists widget blueprints in a content folder.
	 * @param FolderPath Content folder to search, e.g. "/Game/UI". Searches recursively.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	static TArray<FSoftObjectPath> ListWidgetBlueprints(const FString& FolderPath);

	/**
	 * Lists available widget classes, optionally filtered by name substring.
	 * @param Filter Substring to match against class names. Pass empty string to return all classes.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	static TArray<FUMGWidgetClassEntry> ListWidgetClasses(const FString& Filter = TEXT(""));

	/**
	 * Returns the Category, Description, and panel flag for a single widget class.
	 * Returns an empty entry if WidgetClass is null.
	 * @param WidgetClass The widget class to inspect.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	static FUMGWidgetClassEntry GetWidgetClassInfo(TSubclassOf<UWidget> WidgetClass);

	/**
	 * Returns navigation/focus documentation for a container widget class - both layout panels
	 * (UScrollBox, UVerticalBox, ...) and list views (UListView, UTileView, ...). Reads from the class's
	 * Navigation* UCLASS meta and its ancestors', so it needs only a class, not a widget instance.
	 * @param WidgetClass The container widget class to inspect.
	 * @return The class's navigation documentation; bDocumented is false when no Navigation* meta is found on the class or any ancestor.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	static FUMGNavigationDoc GetContainerWidgetNavigationDoc(TSubclassOf<UWidget> WidgetClass);

	// ---- Modification ----

	/**
	 * Moves a widget to a new parent panel at the specified position. Returns updated widget info with new Slot.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widget The widget to move.
	 * @param NewParent The destination panel widget.
	 * @param ChildIndex Position in new parent's child list (0 = first child). -1 (default) appends to end.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	static FUMGWidgetInfo MoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, UPanelWidget* NewParent, int32 ChildIndex = -1);

	/**
	 * Removes a widget and its children from the tree.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widget The widget to remove (along with its children).
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	static bool RemoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget);

	/**
	 * Renames a widget. Returns updated widget info or empty on failure.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widget The widget to rename.
	 * @param NewDisplayName The new display name.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	static FUMGWidgetInfo RenameWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, const FString& NewDisplayName);

	/**
	 * Sets the bIsVariable flag.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widget The widget to update.
	 * @param bIsVariable True to expose as a blueprint variable, false to hide it.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	static void ToggleWidgetAsVariable(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, bool bIsVariable);

	/**
	 * Adds a Blueprint event handler graph node bound to a widget's multicast delegate event,
	 *
	 * Typical events: UButton::OnClicked / OnPressed / OnReleased / OnHovered / OnUnhovered,
	 * UCheckBox::OnCheckStateChanged, USlider::OnValueChanged. The matching delegate
	 * UPROPERTY must exist on PropertyClass (or a parent of it).
	 *
	 * Preconditions:
	 *   - PropertyName must exist in the blueprint.
	 *   - PropertyClass must be the widget's class (or a parent class) that declares the delegate.
	 *
	 * @param WidgetBlueprint The widget blueprint that will own the event handler.
	 * @param EventName       Name of the multicast delegate UPROPERTY on PropertyClass (e.g. "OnClicked").
	 * @param PropertyName    Name of the blueprint variable owning the event.
	 * @param PropertyClass   Class declaring the delegate, typically the widget's class (e.g. UButton::StaticClass()).
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	static bool BindToEventProperty(UWidgetBlueprint* WidgetBlueprint, const FName EventName, FName PropertyName, UClass* PropertyClass);

	/**
	 * Wraps one or more widgets in a new panel widget of the specified class.
	 * Only the root-most widgets in the selection are wrapped — children of other selected widgets
	 * are skipped because their parent will be wrapped. Returns info for each newly created wrapper.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widgets         The widgets to wrap. Must all be in WidgetBlueprint's tree.
	 * @param WrapperClass    The panel widget class to wrap with (must be a UPanelWidget subclass).
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	static TArray<FUMGWidgetInfo> WrapWidgets(UWidgetBlueprint* WidgetBlueprint, TArray<UWidget*> Widgets, TSubclassOf<UPanelWidget> WrapperClass);

	// ---- Widget Description ----

	/**
	 * Full property dump of every widget in the tree.
	 * Each line: [N] Type Name  Prop:Value ...  slot:(SlotProp:Value ...)
	 * N is the 0-based index into result.Widgets -- use result.Widgets[N] to get the widget ref without text parsing.
	 * @param WidgetBlueprint  The WBP asset.
	 * @param StartWidget      nullptr = full tree from root.
	 * @param MaxDepth         -1 = no limit; 0 = StartWidget only; N = N levels.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMGToolSet|WidgetDescription")
	static FUMGWidgetDescriptionResult GetWidgetDescription(const UWidgetBlueprint* WidgetBlueprint, const UWidget* StartWidget = nullptr, int32 MaxDepth = -1);

	/**
	 * Returns the maximum depth of the widget tree. Depth: root with no children = 0; root + children = 1; etc.
	 *
	 * @return Depth as int32; -1 on error.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMG|WidgetDescription")
	static int32 GetWidgetTreeDepth(
		const UWidgetBlueprint* WidgetBlueprint,
		const UWidget* StartWidget = nullptr);


	// ---- UI Components ----

	/**
	 * Adds a UI component of the given class to the named widget.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param WidgetName Name of the widget instance to add the component to.
	 * @param ComponentClass The UIComponent subclass to add.
	 * @return Info for the widget the component was added to, including the populated UIComponents array. Returns an empty info on failure.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Components")
	static FUMGWidgetInfo AddUIComponent(UWidgetBlueprint* WidgetBlueprint, FName WidgetName, TSubclassOf<UUIComponent> ComponentClass);

	/**
	 * Removes a UI component of the given class from the named widget.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param WidgetName Name of the widget instance to remove the component from.
	 * @param ComponentClass The UIComponent subclass to remove.
	 * @return True if the component was removed, false if it was not found.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Components")
	static bool RemoveUIComponent(UWidgetBlueprint* WidgetBlueprint, FName WidgetName, TSubclassOf<UUIComponent> ComponentClass);

	/**
	 * Moves a UI component before or after another component on the same widget.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param WidgetName Name of the widget instance whose component to move.
	 * @param ComponentClassToMove The UIComponent subclass to reorder.
	 * @param RelativeToComponentClass The UIComponent subclass to move relative to.
	 * @param bMoveAfter True to place after RelativeToComponentClass, false to place before.
	 * @return True if the component was moved, false if either component was not found.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Components")
	static bool MoveUIComponent(UWidgetBlueprint* WidgetBlueprint, FName WidgetName, TSubclassOf<UUIComponent> ComponentClassToMove, TSubclassOf<UUIComponent> RelativeToComponentClass, bool bMoveAfter);

	/**
	 * Replaces a widget instance in the blueprint's widget tree with a new instance created from a
	 * different template widget class. Preserves references for members that exist on both classes
	 * with a compatible type/signature: bindings, BP graph variable references, animation
	 * bindings, and delegate bindings. Members without a compatible counterpart on the new class
	 * are listed in the returned report; references to those members in the outer blueprint will
	 * become orphaned graph nodes / dangling bindings.
	 *
	 * @param WidgetBlueprint    The widget blueprint containing the widget to replace.
	 * @param WidgetToReplace    The widget instance to replace (must be in WidgetBlueprint's tree).
	 * @param TemplateClass      The widget class to create the replacement from.
	 * @return Report whose bSuccess flag indicates whether the replacement happened, MissingReferencesWarning
	 *         describes warnings that need action, and the Unmatched* arrays list members that have no
	 *         compatible counterpart on the new class (with the *Referenced* subsets being the
	 *         ones the blueprint actually uses today).
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	static FWidgetReplacementReport ReplaceWidgetWithTemplate(UWidgetBlueprint* WidgetBlueprint, UWidget* WidgetToReplace, TSubclassOf<UWidget> TemplateClass);

	/**
	 * Replaces a host widget with the content of one of its named slots. The host must implement
	 * INamedSlotInterface (e.g., a UUserWidget exposing named slots). The slot's content widget is
	 * moved up to take the host's place in the tree.
	 *
	 * @param WidgetBlueprint    The widget blueprint containing the host widget.
	 * @param WidgetToReplace    The host widget to replace.
	 * @param NamedSlot          The slot whose content replaces WidgetToReplace.
	 * @return true on success, false if validation failed.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	static bool ReplaceWidgetWithNamedSlot(UWidgetBlueprint* WidgetBlueprint, UWidget* WidgetToReplace, FName NamedSlot);

	/**
	 * Replaces a panel widget with its first child, removing the panel from the tree.
	 * The widget to replace must be a UPanelWidget with only one child.
	 *
	 * @param WidgetBlueprint    The widget blueprint containing the panel widget.
	 * @param WidgetToReplace    The panel widget to replace with its first child.
	 * @return true on success, false if validation failed.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	static bool ReplaceWidgetWithChild(UWidgetBlueprint* WidgetBlueprint, UWidget* WidgetToReplace);

	// ---- Lifecycle ----

	/**
	 * Compiles a widget blueprint. Returns false with error details if compilation fails.
	 * Errors include missing BindWidget bindings, type mismatches, and graph errors.
	 * @param WidgetBlueprint The widget blueprint to compile.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|Lifecycle")
	static bool CompileWidgetBlueprint(UWidgetBlueprint* WidgetBlueprint);

	//~ Begin UToolsetDefinition
	// Hides the Blueprint-graph authoring tools (widget-variable toggling, delegate binding)
	// when the host is restricted.
	virtual TArray<FName> GetToolsToHide(const TSharedRef<UE::ToolsetRegistry::IToolsetPermissionProvider>& Provider) const override;
	//~ End UToolsetDefinition
};
