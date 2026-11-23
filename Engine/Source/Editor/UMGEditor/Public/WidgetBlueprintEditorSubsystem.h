// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Components/PanelSlot.h"
#include "Components/PanelWidget.h"
#include "Components/Widget.h"
#include "Engine/Blueprint.h"
#include "Extensions/UIComponent.h"
#include "WidgetBlueprintEditorUtils.h"
#include "EditorSubsystem.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "WidgetBlueprintEditorSubsystem.generated.h"

#define UE_API UMGEDITOR_API

class UWidgetBlueprint;
class UPanelWidget;
class FWidgetBlueprintEditor;

// ============================================================================
// Structs
// ============================================================================

/** Info for a single UI component attached to a widget instance. */
USTRUCT(BlueprintType, MinimalAPI)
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
 *   - bInherited true   -> defined by a parent class (C++ or Widget Blueprint), not in this blueprint
 */
USTRUCT(BlueprintType, MinimalAPI)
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

	/** True if this widget is inherited: declared by the C++ parent class, or part of a parent Widget Blueprint's tree. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bInherited = false;

	/** UI components attached to this widget, in display order. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TArray<FUMGUIComponentInfo> UIComponents;

	/** True when the info describes a widget; the failure value of the operations that return one is an empty info. */
	explicit operator bool() const
	{
		return Widget != nullptr;
	}
};

/** Named slot binding entry. Returned by GetNamedSlots. */
USTRUCT(BlueprintType, MinimalAPI)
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
USTRUCT(BlueprintType, MinimalAPI)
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

	/** Number of inherited widgets (see FUMGWidgetInfo::bInherited). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	int32 InheritedWidgetCount = 0;

	/** Number of named slot bindings. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	int32 NamedSlotCount = 0;
};

/** Combined result from GetWidgets: blueprint info + full widget tree. */
USTRUCT(BlueprintType, MinimalAPI)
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

/** Widget class entry for ListWidgetClasses and GetWidgetClassInfo. */
USTRUCT(BlueprintType, MinimalAPI)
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
USTRUCT(BlueprintType, MinimalAPI)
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
USTRUCT(BlueprintType, MinimalAPI)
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

/** One BindWidget or BindWidgetAnim property a widget blueprint must satisfy, and its status. Returned by GetBindWidgetRequirements. */
USTRUCT(BlueprintType, MinimalAPI)
struct FUMGBindWidgetRequirement
{
	GENERATED_BODY()

	/** The property name. The blueprint satisfies it with a widget or animation of the same name. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	FName PropertyName;

	/** The class the widget or animation must be, or derive from. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UClass> RequiredClass = nullptr;

	/** The class that declares the property. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	TObjectPtr<UClass> DeclaringClass = nullptr;

	/** True for a BindWidgetAnim property, false for a BindWidget property. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bIsAnimation = false;

	/** True for BindWidgetOptional and BindWidgetAnimOptional. A missing optional binding is not a compile error. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bIsOptional = false;

	/** True if the blueprint, or the nearest parent widget blueprint with a widget tree, has a widget or animation with this name. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bIsBound = false;

	/** True if the bound widget or animation is a RequiredClass. Always false when bIsBound is false. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGToolSet")
	bool bIsCorrectClass = false;
};

/**
 * One member (property or function) on the old widget class that has no compatible counterpart
 * on the new class, paired with a human-readable explanation: "no member of that name on the new
 * class" vs "name exists but the type/signature is incompatible".
 */
USTRUCT(BlueprintType, MinimalAPI)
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
USTRUCT(BlueprintType, MinimalAPI)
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

/**
 * Creates and edits UMG Widget Blueprints: builds and rearranges the widget tree,
 * manages named slots and UI components, wraps and replaces widgets, and compiles.
 * Load this when working with UMG / Widget Blueprint (UserWidget-based) UI assets.
 */
UCLASS(MinimalAPI)
class UWidgetBlueprintEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

	friend class FWidgetBlueprintEditorUtils;

public:

	/**
	 * Lower-level overload that creates a Widget Blueprint directly into InParent with the given Name.
	 * Intended for asset factories that have already resolved the package and name.
	 *
	 * @param InParent            Package or outer object to create the blueprint in.
	 * @param Name                Name for the blueprint UObject.
	 * @param BlueprintType       Type of blueprint (typically BPTYPE_Normal).
	 * @param ParentClass         The parent UUserWidget class.
	 * @param RootWidgetClass     Optional root panel widget class. Pass null to leave the root unset.
	 * @param CallingContext      Opaque context name passed to FKismetEditorUtilities (used for analytics).
	 * @param bRegisterAndCompile When true (default), marks the package dirty, registers missing GUIDs,
	 *                            compiles the blueprint, and notifies the asset registry. Pass false when
	 *                            the calling framework (e.g. UFactory) already handles these steps.
	 */
	static UE_API UWidgetBlueprint* CreateWidgetBlueprint(UObject* InParent, FName Name, EBlueprintType BlueprintType, TSubclassOf<UUserWidget> ParentClass, TSubclassOf<UWidget> RootWidgetClass = nullptr, FName CallingContext = NAME_None, bool bRegisterAndCompile = true);

	/**
	 * Adds a widget to the blueprint's widget tree.
	 * - If ParentWidget is null and the tree has no root, sets the new widget as the root.
	 * - Otherwise adds to ParentWidget at ChildIndex.
	 * Returns true on success, false on failure (OutErrorMessage will contain details).
	 */
	static UE_API bool AddWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* NewWidget, UWidget* ParentWidget, int32 ChildIndex, FText& OutErrorMessage);

	/** Returns true if a widget can be added to the specified parent in the given blueprint. */
	static UE_API bool CanAddToParent(UWidgetBlueprint* WidgetBlueprint, UWidget* ParentWidget, FText& OutErrorMessage);

	/** Creates a widget instance based on the class of the asset. */
	static UE_API UWidget* CreateWidgetFromAsset(UWidgetBlueprint* WidgetBlueprint, const FAssetData& AssetData, UWidgetTree* RootWidgetTree, FText& OutErrorMessage);

	/**
	 * Creates a widget instance directly from a widget class, in the blueprint's widget tree.
	 *
	 * @param WidgetBlueprint     The widget blueprint whose widget tree will own the new widget.
	 * @param WidgetClass         Class to instance. Abstract and deprecated classes are rejected.
	 * @param bCreatedFromPalette When true, notifies the new widget it came from the palette, letting it
	 *                            apply the default setup the UMG editor gives a user-placed widget.
	 * @param OutErrorMessage     Filled on failure with a description of what went wrong.
	 * @return The new widget, or null on failure.
	 */
	static UE_API UWidget* CreateWidgetFromClass(UWidgetBlueprint* WidgetBlueprint, TSubclassOf<UWidget> WidgetClass, bool bCreatedFromPalette, FText& OutErrorMessage);

	/** Returns true if making ChildWidget a child of ParentWidget would not create a cycle in the widget hierarchy. */
	static UE_API bool IsParentChildCycleFree(UWidgetBlueprint* WidgetBlueprint, UWidget* ChildWidget, UWidget* ParentWidget);

	/**
	 * Renames a widget and updates the references to it. Returns updated widget info, or an empty info (with a script error) when the name is rejected.
	 * References updated by the rename: widget animation bindings, property bindings, MVVM view bindings, Blueprint variable getters/setters, bound widget events
	 * and other variable references in this blueprint's graphs and in loaded dependent blueprints, the desired focus widget, navigation rules and UI Component targets.
	 * Not updated: references by name from C++ code, scripts or unloaded assets. Renaming a widget away from a parent class BindWidget property name drops that binding.
	 * Rejected when the name is empty, too long, already used by another widget or object, or conflicts with an existing variable or function.
	 * A name matching a parent class BindWidget property is accepted only if the widget is of that property's type, and then binds the widget to it.
	 * Variables in child blueprints that collide with the new name are renamed. The blueprint is marked as structurally modified but is not compiled.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widget The widget to rename. Must be in WidgetBlueprint's tree.
	 * @param NewDisplayName The new display label. The widget's object and variable name is this string with invalid characters removed; read it from the returned WidgetName.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	UE_API FUMGWidgetInfo RenameWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, const FString& NewDisplayName);

	/** Validates that a widget can be renamed to NewName. Returns true if the rename is valid; fills OutErrorMessage on failure. */
	static UE_API bool VerifyWidgetRename(UWidgetBlueprint* WidgetBlueprint, UWidget* TemplateWidget, const FText& NewName, FText& OutErrorMessage);

	/**
	 * Sets the bIsVariable flag.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widget The widget to update.
	 * @param bIsVariable True to expose as a blueprint variable, false to hide it.
	 * @param bMarkBlueprintModified True to mark the blueprint structurally modified after the change.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	UE_API void ToggleWidgetAsVariable(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, bool bIsVariable, bool bMarkBlueprintModified = true);

	/**
	 * Removes a widget instance that was freshly added to the tree. Use RemoveWidget for any delete operations after a widget has been added.
	 * RemoveTransientWidgetFromTree assumes the widget has no references. RemoveWidget is a complete version that cleans all references.
	 */
	static UE_API void RemoveTransientWidgetFromTree(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget);

	/**
	 * Returns true if Class declares (or inherits) a property with Property's name and a compatible
	 * type. On failure OutError is populated with the reason ("no member of that name on the new
	 * class" vs "name exists but the type is incompatible"). On success OutError is left untouched.
	 * Used both internally by FixupWidgetBlueprintReferences and by higher layers (e.g. UMG toolset)
	 * that need to audit member compatibility ahead of a widget replacement.
	 */
	static UE_API bool DoesPropertyExistInClass(UClass* Class, FProperty* Property, FText& OutError);

	/**
	 * Returns true if Class declares (or inherits) a function with Function's name and a signature
	 * compatible with Function. On failure OutError is populated with the reason ("no function of
	 * that name on the new class" vs "name exists but the signature is incompatible"). On success
	 * OutError is left untouched.
	 */
	static UE_API bool DoesFunctionExistInClass(UClass* Class, UFunction* Function, FText& OutError);

	/**
	 * Wraps one or more widgets in a new panel widget of the specified class.
	 * Only the root-most widgets in the selection are wrapped - children of other selected widgets
	 * are skipped because their parent will be wrapped. Returns info for each newly created wrapper.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widgets         The widgets to wrap. Must all be in WidgetBlueprint's tree.
	 * @param WrapperClass    The panel widget class to wrap with (must be a UPanelWidget subclass).
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	UE_API TArray<FUMGWidgetInfo> WrapWidgets(UWidgetBlueprint* WidgetBlueprint, TArray<UWidget*> Widgets, TSubclassOf<UPanelWidget> WrapperClass);

	/** Builds the info record for Widget; Parent is the panel that holds it, or null. */
	static UE_API FUMGWidgetInfo GetWidgetInfo(UWidget* Widget, UPanelWidget* Parent);

	// ---- Widget Tree Traversal ----

	/**
	 * Source-asset counterpart of UWidgetBlueprintGeneratedClass::FindWidgetTreeOwningClass: WidgetBlueprint
	 * if its tree has a root widget, otherwise the nearest ancestor Widget Blueprint whose tree has one.
	 * Returns WidgetBlueprint when no ancestor has a root either.
	 */
	static UE_API const UWidgetBlueprint* FindWidgetTreeOwningBlueprint(const UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Depth-first walk of a widget tree. Calls Visitor once per widget in order.
	 * Handles panel children and named slot content. Cycle-safe.
	 * Walks the FindWidgetTreeOwningBlueprint tree, with WidgetBlueprint's content in the inherited named slots it fills.
	 *
	 * @param WidgetBlueprint  Blueprint to traverse.
	 * @param StartWidget      nullptr = walk from root widget.
	 * @param MaxDepth         -1 = no limit; 0 = StartWidget only; N = N levels of descent.
	 * @param Visitor          Called per widget: (Widget, Depth, SlotName).
	 *                         Depth is 0 at StartWidget. SlotName is NAME_None for panel
	 *                         children; the named slot name for named slot content.
	 */
	static UE_API void WalkWidgetTree(
		const UWidgetBlueprint* WidgetBlueprint,
		const UWidget* StartWidget,
		int32 MaxDepth,
		TFunctionRef<void(const UWidget* Widget, int32 Depth, FName SlotName)> Visitor);

	/**
	 * Returns the maximum depth of the widgets WalkWidgetTree visits from StartWidget.
	 * A leaf = 0; a node with one level of children = 1.
	 * Returns -1 if WidgetBlueprint or its WidgetTree is null.
	 */
	static UE_API int32 ComputeWidgetTreeDepth(
		const UWidgetBlueprint* WidgetBlueprint,
		const UWidget* StartWidget = nullptr);

	/** Returns true if widget can be added to namedslot (nameslot has no child, no circular references, valid parent-child chain). */
	static UE_API bool CanSetContentInNamedSlot(UWidgetBlueprint* WidgetBlueprint, INamedSlotInterface* NamedSlotHost, FName SlotName, UWidget* Content, FText& OutErrorMessage);

	static UE_API void AddNewContentToNamedSlot(UWidgetBlueprint* WidgetBlueprint, INamedSlotInterface* NamedSlotHost, FName SlotName, UWidget* Content);

	static UE_API void MoveContentToNamedSlot(UWidgetBlueprint* WidgetBlueprint, INamedSlotInterface* NamedSlotHost, FName SlotName, UWidget* Content);

	// ---- C++ overloads that report a failure through OutErrorMessage instead of a script error ----

	static UE_API bool MoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, UPanelWidget* NewParent, int32 ChildIndex, FText& OutErrorMessage);

	static UE_API bool RemoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, FText& OutErrorMessage);

	static UE_API bool BindToEventProperty(UWidgetBlueprint* WidgetBlueprint, FName EventName, FName PropertyName, UClass* PropertyClass, bool bShouldJumpToNode, FText& OutErrorMessage);

	static UE_API bool ReplaceWidgetWithTemplate(UWidgetBlueprint* WidgetBlueprint, UWidget* WidgetToReplace, TSubclassOf<UWidget> TemplateClass, FText& OutErrorMessage);

	static UE_API UWidget* AddUIComponent(UWidgetBlueprint* WidgetBlueprint, UClass* ComponentClass, FName WidgetName, FText& OutErrorMessage);

	static UE_API bool RemoveUIComponent(UWidgetBlueprint* WidgetBlueprint, UClass* ComponentClass, FName WidgetName, FText& OutErrorMessage);

	static UE_API bool MoveUIComponent(UWidgetBlueprint* WidgetBlueprint, UClass* ComponentClassToMove, UClass* RelativeToComponentClass, FName WidgetName, bool bMoveAfter, FText& OutErrorMessage);

	static UE_API bool ReplaceWidgetWithChild(UWidgetBlueprint* WidgetBlueprint, UWidget* WidgetToReplace, FText& OutErrorMessage);

	static UE_API bool ReplaceWidgetWithNamedSlot(UWidgetBlueprint* WidgetBlueprint, UWidget* WidgetToReplace, FName NamedSlot, FWidgetBlueprintEditorUtils::EDeleteWidgetWarningType DeleteWarningType, FText& OutErrorMessage);

	// ---- Reflected authoring API (PythonCallable, AICallable) ----

	// ---- Creation ----

	/**
	 * Creates a new Widget Blueprint asset. Returns the blueprint or nullptr on failure.
	 * @param FolderPath Content folder path, e.g. "/Game/UI/Widgets".
	 * @param AssetName Name for the new blueprint asset.
	 * @param ParentClass The parent UUserWidget class.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Creation")
	UE_API UWidgetBlueprint* CreateWidgetBlueprint(const FString& FolderPath, const FString& AssetName, TSubclassOf<UUserWidget> ParentClass);

	/**
	 * Adds a widget to the tree at the specified position.
	 * When ParentWidget is null and no root exists, the new widget becomes the root of the tree.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param WidgetClass The widget class to instantiate.
	 * @param WidgetDisplayName Display name for the new widget instance.
	 * @param ParentWidget The panel widget to add to. Pass null to add to root, or to make this widget the root if the tree is empty.
	 * @param ChildIndex Position in parent's child list (0 = first child). -1 (default) appends to end.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Creation")
	UE_API FUMGWidgetInfo CreateAndAddWidget(UWidgetBlueprint* WidgetBlueprint, TSubclassOf<UWidget> WidgetClass, const FString& WidgetDisplayName, UWidget* ParentWidget = nullptr, int32 ChildIndex = -1);

	/**
	 * Moves or adds content for a named slot. Use this to set new widget based on WidgetClass or attempt to find a widget in a tree by WidgetName.
	 * Returns full widget info including Slot pointer.
	 * The named slot must already exist. For an inherited slot (HostWidget null) the
	 * slot must be declared by a parent class; otherwise the slot must be one the HostWidget exposes. Fails otherwise.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param SlotName Name of the slot to fill (e.g., "content", "header").
	 * @param WidgetClass The widget class to place in the slot.
	 * @param WidgetName Name to find or create the new widget instance with.
	 * @param HostWidget The widget instance in WidgetBlueprint's tree that owns the named slot, or null if it's an inherited namedslot.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Creation")
	UE_API FUMGWidgetInfo SetNamedSlotContent(UWidgetBlueprint* WidgetBlueprint, FName SlotName, TSubclassOf<UWidget> WidgetClass, FName WidgetName, UWidget* HostWidget = nullptr);

	// ---- Palette Favorites ----

	/** Returns the Palette entry names in the Favorites category, as stored in the per-project user settings. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Palette")
	UE_API TArray<FString> GetPaletteFavorites();

	/**
	 * Adds a Palette entry to the Favorites category and saves the per-project user settings.
	 * Open palettes drop names that match no entry the next time they rebuild.
	 * @param EntryName The name the Palette shows for the entry, e.g. "Border" or a widget blueprint's asset name.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Palette")
	UE_API void AddPaletteFavorite(const FString& EntryName);

	/**
	 * Removes a Palette entry from the Favorites category and saves the per-project user settings.
	 * @param EntryName The name the Palette shows for the entry. Must be a current favorite.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Palette")
	UE_API void RemovePaletteFavorite(const FString& EntryName);

	// ---- Query ----

	/**
	 * Returns blueprint info and all widgets in depth-first order.
	 * Children within each parent are in their panel slot order - the hierarchy order shown in the designer.
	 * @param WidgetBlueprint The widget blueprint asset (e.g. "/Game/UI/WBP_MyWidget"), excluding the "_C" suffix.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	UE_API FUMGWidgetTreeInfo GetWidgets(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Returns available named slots and their content, if any (separate from tree hierarchy).
	 * @param WidgetBlueprint The widget blueprint to query.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	UE_API TArray<FUMGNamedSlotEntry> GetNamedSlots(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Returns the BindWidget and BindWidgetAnim properties the blueprint's parent and skeleton classes declare,
	 * with whether the blueprint satisfies each one (the Bind Widgets tab of the widget editor).
	 * The skeleton class is current only after the blueprint compiles.
	 * @param WidgetBlueprint The widget blueprint to query.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	UE_API TArray<FUMGBindWidgetRequirement> GetBindWidgetRequirements(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Lists widget blueprints in a content folder.
	 * @param FolderPath Content folder to search, e.g. "/Game/UI". Searches recursively.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	UE_API TArray<FSoftObjectPath> ListWidgetBlueprints(const FString& FolderPath);

	/**
	 * Lists available widget classes, optionally filtered by name substring.
	 * @param Filter Substring to match against class names. Pass empty string to return all classes.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	UE_API TArray<FUMGWidgetClassEntry> ListWidgetClasses(const FString& Filter = TEXT(""));

	/**
	 * Returns the Category, Description, and panel flag for a single widget class.
	 * Returns an empty entry if WidgetClass is null.
	 * @param WidgetClass The widget class to inspect.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	UE_API FUMGWidgetClassEntry GetWidgetClassInfo(TSubclassOf<UWidget> WidgetClass);

	/**
	 * Renders the designer preview and saves it as a PNG file (File > Export as PNG in the widget editor, without the save dialog).
	 * The image size follows the blueprint's design size settings. Uses the open editor's preview, or a temporary design time
	 * instance when the blueprint is not open.
	 * @param WidgetBlueprint The widget blueprint to render. Must be compiled.
	 * @param Filename Absolute or project-relative path of the PNG file to write. Missing folders are created and an existing file is replaced.
	 * @return true if the file was written.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Preview")
	UE_API bool ExportWidgetPreviewToPNG(UWidgetBlueprint* WidgetBlueprint, const FString& Filename);

	/** Same as above, but reports a failure through OutErrorMessage instead of a script error. */
	static UE_API bool ExportWidgetPreviewToPNG(UWidgetBlueprint* WidgetBlueprint, const FString& Filename, FText& OutErrorMessage);

	/**
	 * Returns navigation/focus documentation for a container widget class - both layout panels
	 * (UScrollBox, UVerticalBox, ...) and list views (UListView, UTileView, ...). Reads from the class's
	 * Navigation* UCLASS meta and its ancestors', so it needs only a class, not a widget instance.
	 * @param WidgetClass The container widget class to inspect.
	 * @return The class's navigation documentation; bDocumented is false when no Navigation* meta is found on the class or any ancestor.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Query")
	UE_API FUMGNavigationDoc GetContainerWidgetNavigationDoc(TSubclassOf<UWidget> WidgetClass);

	// ---- Modification ----

	/**
	 * Moves a widget to a new parent panel at the specified position, within one widget blueprint. Returns updated widget info with new Slot, or an empty info (with a script error) when the move is rejected.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widget The widget to move. Must be in WidgetBlueprint's tree.
	 * @param NewParent The destination panel widget. Must be in WidgetBlueprint's tree.
	 * @param ChildIndex Position in new parent's child list (0 = first child). -1 (default) appends to end.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	UE_API FUMGWidgetInfo MoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, UPanelWidget* NewParent, int32 ChildIndex = -1);

	/**
	 * Removes a widget and its children from the tree.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Widget The widget to remove (along with its children).
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	UE_API bool RemoveWidget(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget);

	/**
	 * Adds a Blueprint event handler graph node bound to a widget's multicast delegate event.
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
	 * @param bShouldJumpToNode When true, the editor focuses the existing handler node if the event is already bound (this returns false without a script error) and the newly created node otherwise.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	UE_API bool BindToEventProperty(UWidgetBlueprint* WidgetBlueprint, const FName EventName, FName PropertyName, UClass* PropertyClass, bool bShouldJumpToNode = false);

	// ---- UI Components ----

	/**
	 * Adds a UI component of the given class to the named widget.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param WidgetName Name of the widget instance to add the component to.
	 * @param ComponentClass The UIComponent subclass to add.
	 * @return Info for the widget the component was added to, including the populated UIComponents array. Returns an empty info on failure.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Components")
	UE_API FUMGWidgetInfo AddUIComponent(UWidgetBlueprint* WidgetBlueprint, FName WidgetName, TSubclassOf<UUIComponent> ComponentClass);

	/**
	 * Removes a UI component of the given class from the named widget.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param WidgetName Name of the widget instance to remove the component from.
	 * @param ComponentClass The UIComponent subclass to remove.
	 * @return True if the component was removed, false if it was not found.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Components")
	UE_API bool RemoveUIComponent(UWidgetBlueprint* WidgetBlueprint, FName WidgetName, TSubclassOf<UUIComponent> ComponentClass);

	/**
	 * Moves a UI component before or after another component on the same widget.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param WidgetName Name of the widget instance whose component to move.
	 * @param ComponentClassToMove The UIComponent subclass to reorder.
	 * @param RelativeToComponentClass The UIComponent subclass to move relative to.
	 * @param bMoveAfter True to place after RelativeToComponentClass, false to place before.
	 * @return True if the component was moved, false if either component was not found.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Components")
	UE_API bool MoveUIComponent(UWidgetBlueprint* WidgetBlueprint, FName WidgetName, TSubclassOf<UUIComponent> ComponentClassToMove, TSubclassOf<UUIComponent> RelativeToComponentClass, bool bMoveAfter);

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
	 *         ones the blueprint actually uses).
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	UE_API FWidgetReplacementReport ReplaceWidgetWithTemplate(UWidgetBlueprint* WidgetBlueprint, UWidget* WidgetToReplace, TSubclassOf<UWidget> TemplateClass);

	/**
	 * Replaces a host widget with the content of one of its named slots. The host must implement
	 * INamedSlotInterface (e.g., a UUserWidget exposing named slots). The slot's content widget is
	 * moved up to take the host's place in the tree.
	 *
	 * @param WidgetBlueprint    The widget blueprint containing the host widget.
	 * @param WidgetToReplace    The host widget to replace.
	 * @param NamedSlot          The slot whose content replaces WidgetToReplace.
	 * @param bWarnAndAskUser    When true, the user is prompted if the replaced host is referenced as a Blueprint variable. When false (default) the host is deleted silently.
	 * @return true on success, false if validation failed.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	UE_API bool ReplaceWidgetWithNamedSlot(UWidgetBlueprint* WidgetBlueprint, UWidget* WidgetToReplace, FName NamedSlot, bool bWarnAndAskUser = false);

	/**
	 * Replaces a panel widget with its first child, removing the panel from the tree.
	 * The widget to replace must be a UPanelWidget with only one child.
	 *
	 * @param WidgetBlueprint    The widget blueprint containing the panel widget.
	 * @param WidgetToReplace    The panel widget to replace with its first child.
	 * @return true on success, false if validation failed.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Modification")
	UE_API bool ReplaceWidgetWithChild(UWidgetBlueprint* WidgetBlueprint, UWidget* WidgetToReplace);

	// ---- Palette ----

	/**
	 * Returns the category the widget blueprint is listed under in the designer Palette.
	 * @param WidgetBlueprint The widget blueprint to query.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "UMG|Palette")
	UE_API FText GetPaletteCategory(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Sets the category the widget blueprint is listed under in the designer Palette, and rebuilds open palettes.
	 * The category is also stored as an asset registry tag, so palettes can list the blueprint before it is loaded.
	 * @param WidgetBlueprint The widget blueprint to modify.
	 * @param Category The new category. Cannot be empty or whitespace.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Palette")
	UE_API void SetPaletteCategory(UWidgetBlueprint* WidgetBlueprint, const FText& Category);

	// ---- Lifecycle ----

	/**
	 * Compiles a widget blueprint. Returns false with error details if compilation fails.
	 * Errors include missing BindWidget bindings, type mismatches, and graph errors.
	 * @param WidgetBlueprint The widget blueprint to compile.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Lifecycle")
	UE_API bool CompileWidgetBlueprint(UWidgetBlueprint* WidgetBlueprint);

	/** The editor subsystem, or null when there is no editor. */
	static UE_API UWidgetBlueprintEditorSubsystem* Get();

	//~ Begin IToolsetProvider
	virtual bool UsesInstanceDispatch() const override { return true; }
	UE_API virtual UObject* ResolveToolDispatchTarget() const override;
	// Hides the Blueprint-graph authoring tools (widget-variable toggling, delegate binding)
	// when the host is restricted.
	UE_API virtual TArray<FName> GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider

private:
	static bool RenameWidgetInternal(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget, const FString& NewDisplayName);

	static void FixupWidgetBlueprintReferences(UWidgetBlueprint* WidgetBlueprint, UClass* OldClass, UClass* NewWidgetClass, FName VariableName);

	static bool ReplaceWidgetsWithTemplateClass(UWidgetBlueprint* BP, TSet<UWidget*> Widgets, TSharedPtr<FWidgetTemplateClass> TemplateClass, FWidgetBlueprintEditorUtils::EReplaceWidgetNamingMethod NewWidgetNamingMethod);

	static void SetNamedSlotContent(UWidgetBlueprint* WidgetBlueprint, INamedSlotInterface* NamedSlotHost, FName SlotName, UWidget* Content);

	/** Imports properties exported from a slot of SourceSlotClass, matching enum properties by type where the slot classes name them differently. */
	static void ImportPropertiesFromText(UPanelSlot* Slot, const UClass* SourceSlotClass, const TMap<FName, FString>& ExportedProperties);
};

#undef UE_API
