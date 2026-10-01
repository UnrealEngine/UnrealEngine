// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MVVMBlueprintView.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "Types/MVVMConversionFunctionValue.h"
#include "UObject/UnrealType.h"

#include "MVVMToolset.generated.h"

/* Information about a conversion function. Note, can either be a function or node. */
USTRUCT(BlueprintType)
struct FMVVMViewConversionFunctionDescription
{
	GENERATED_BODY()

	/* If the conversion function is a UFunction, this value will be set */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	TObjectPtr<const UFunction> ConversionFunction;

	/* If the conversion function is a UK2Node, this value will be set */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	TSubclassOf<UK2Node> ConversionNode;
};

/* Information about an existing MVVM View event binding. */
USTRUCT(BlueprintType)
struct FMVVMViewEventBindingDescription
{
	GENERATED_BODY()

	/* The underlying event binding object. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	TObjectPtr<UMVVMBlueprintViewEvent> Event;

	/* Human readable display name of the event binding. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString DisplayName;

	/* The event property path the binding listens to (e.g. the widget's multicast delegate). */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString EventPath;

	/* The destination property path modified when the event is triggered. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString DestinationPath;

	/* Name of the source widget the event originates from, if the event source is a widget. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FName EventWidgetName;

	/* Id of the source ViewModel the event originates from, if the event source is a ViewModel. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FGuid EventViewModelId;

	/* Whether the event binding is enabled. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	bool bEnabled = false;
};

USTRUCT(BlueprintType)
struct FMVVMViewBindingSource
{
	GENERATED_BODY()

	/* True when Path holds a literal default value rather than a bound property path. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	bool bIsLiteralValue = false;
	
	/* Name of the conversion function input pin this source feeds. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString ArgumentName;

	/*
	The source property path (e.g. "ViewModel.Health"), or a literal default value
	when the conversion input pin is not bound to a property path (see bIsLiteralValue).
	*/
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString Path;
};

/* One direction of a binding's conversion (source -> destination, or destination -> source). */
USTRUCT(BlueprintType)
struct FMVVMViewBindingConversion
{
	GENERATED_BODY()

	/*
	Name of the conversion function for this direction. Empty when this direction has no
	conversion function - the matching direct property path (SourcePath / DestinationPath) is
	used instead, or the binding mode does not drive this direction. "<ERROR>" when a conversion
	function is set but its function reference cannot be resolved.
	*/
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString FunctionName;

	/*
	One entry per conversion input pin (so something like MakeVector(VM.X, VM.Y, VM.Z) would
	have three entries). Split struct pins are not listed themselves; each of their sub-pins
	gets its own entry instead (e.g. "InVector.X"). Empty when FunctionName is empty.
	*/
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	TArray<FMVVMViewBindingSource> Sources;
};

/* Information about an existing MVVM View property binding. */
USTRUCT(BlueprintType)
struct FMVVMViewBindingDescription
{
	GENERATED_BODY()

	/* Unique id of the binding; use with RemoveWidgetViewBinding / SetBindingMode / SetWidgetViewBindingEnabled. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FGuid BindingId;

	/*
	Canonical display name of the binding, of the form "Destination <- Source"
	(or "<->" / "->" depending on the binding mode). Conversion bindings are rendered as
	"Function(Arg1, Arg2, ...)". Not unique: bindings with the same endpoints share the same
	display name. Use BindingId to identify a binding.
	*/
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString DisplayName;

	/*
	The source property path the binding reads from (right-hand side, e.g. "ViewModel.Health").
	Empty when a source-to-destination conversion function supplies the value instead - see
	SourceToDestinationConversion.
	*/
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString SourcePath;

	/*
	The destination property path the binding writes to (left-hand side, e.g. "MyWidget.Text").
	Empty when a destination-to-source conversion function supplies the value instead - see
	DestinationToSourceConversion.
	*/
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString DestinationPath;

	/*
	Forward (source -> destination) conversion, applied for OneTimeToDestination,
	OneWayToDestination and TwoWay bindings. FunctionName is empty when the source is a direct
	property path (see SourcePath).
	*/
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FMVVMViewBindingConversion SourceToDestinationConversion;

	/*
	Backward (destination -> source) conversion, applied for OneWayToSource and TwoWay bindings.
	FunctionName is empty when the destination is a direct property path (see DestinationPath).
	*/
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FMVVMViewBindingConversion DestinationToSourceConversion;

	/* The binding mode (OneWayToDestination, TwoWay, OneWayToSource, etc.). */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	EMVVMBindingMode BindingType = EMVVMBindingMode::OneWayToDestination;

	/* Whether the binding is enabled by default. The instance may enable it at runtime. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	bool bEnabled = false;

	/* Whether the binding is compiled (usable at runtime). If false it is editor-visible only. */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	bool bCompile = false;
};

/* Configuration of a WidgetBlueprint's MVVM View. */
USTRUCT(BlueprintType)
struct FMVVMViewConfig
{
	GENERATED_BODY()

	/* Auto initialize the view sources when the Widget is constructed. */
	UPROPERTY(BlueprintReadWrite, Category = "MVVM")
	bool bInitializeSourcesOnConstruct = true;

	/* Auto initialize the view bindings when the Widget is constructed. Requires bInitializeSourcesOnConstruct. */
	UPROPERTY(BlueprintReadWrite, Category = "MVVM")
	bool bInitializeBindingsOnConstruct = true;

	/* Auto initialize the view events when the Widget is constructed. */
	UPROPERTY(BlueprintReadWrite, Category = "MVVM")
	bool bInitializeEventsOnConstruct = true;

	/* Create the view even when there are no view bindings or events. */
	UPROPERTY(BlueprintReadWrite, Category = "MVVM")
	bool bCreateViewWithoutBindings = false;
};

/*
	Toolset for authoring ModelViewViewModel (MVVM) data on UMG Widget Blueprints.

	The Model-View-ViewModel pattern decouples a UMG widget's presentation (the View)
	from the data and logic that drives it (the ViewModel). Bindings wire individual
	widget properties to ViewModel properties so the UI reflects state changes
	automatically, optionally routing values through conversion functions when the
	source and destination types differ, and event bindings forward widget events
	(multicast delegates) onto the ViewModel.

	This toolset exposes an API to configure WidgetBlueprint's MVVM data:
	  - Author ViewModel Blueprints derived from UMVVMViewModelBase and add
	    typed properties to them.
	  - Discover ViewModels on disk, attach them to a WidgetBlueprint, and list
	    the ones currently registered on a widget.
	  - Create, list, and remove property-to-property view bindings between
	    widgets, ViewModels, and the WidgetBlueprint itself, optionally selecting
	    a conversion function when types don't match.
	  - Create event bindings from widget multicast delegates to ViewModel
	    handlers, and enumerate the events available to bind.
	  - Repair MVVM state on a WidgetBlueprint by regenerating its binding graphs
	    to match the stored binding data.
*/
UCLASS(BlueprintType, Hidden)
class UMVVMToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/*
	Attempts to fixup MVVM data. This function can be called if the MVVM Generated Blueprint graphs like conversion functions report compilation errors.
	It regenerates the graphs to ensure parity with view binding data.
	@param WidgetBlueprint - WidgetBlueprint to fixup
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable), Category = "MVVM")
	static void FixupMVVMData(UWidgetBlueprint* WidgetBlueprint);

	/*
	Creates a new ViewModel asset

	@param ViewModelName - Desired ViewModel asset name.
	@param PackagePath - Target path in which the asset should reside
	@param ParentClass - Class of which the ViewModel should derive. Must derive UMVVMViewModelBase
	@return newly created view model object.
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Write"), Category = "MVVM")
	static UBlueprint* CreateViewModel(const FString& ViewModelName, const FString& PackagePath, UClass* ParentClass);

	/*
	Add a property to an existing ViewModel

	@param ViewModel - ViewModel asset to use.
	@param PropertyName - Desired name of the new property
	@param PropertyType - Desired type of the new property. Corresponds with PinType
	@param DefaultValue - If a default property is desired, string representation of the value
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Write"), Category = "MVVM")
	static void AddViewModelProperty(UBlueprint* ViewModel, const FString& PropertyName, const FString& PropertyType, const FString& DefaultValue);

	/*
	List all ViewModel under the search path

	@param SearchPath - Mount point search path for ViewModel assets
	@return all view model assets that match the path filter.
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Read"), Category = "MVVM")
	static TArray<UClass*> ListViewModels(const FString& SearchPath);

	/*
	List all view models used by a widget Blueprint

	@param WidgetBlueprint - Blueprint to get the view models from
	@return All the view model classes used by the Blueprint
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Read"), Category = "MVVM")
	static TArray<UClass*> ListWidgetViewModels(UWidgetBlueprint* WidgetBlueprint);

	/*
	Adds a ViewModel to the WidgetBlueprint

	@param WidgetBlueprint - Blueprint to use
	@param ViewModelClass - View model class to use.
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Write"), Category = "MVVM")
	static void AddViewModelToWidget(UWidgetBlueprint* WidgetBlueprint, UClass* ViewModelClass);

	/*
	List all view bindings on the WidgetBlueprint (including possible conversion functions).

	@param WidgetBlueprint - WidgetBlueprint to use
	@return A description of every view binding on the Blueprint
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Read"), Category = "MVVM")
	static TArray<FMVVMViewBindingDescription> ListWidgetViewBindings(UWidgetBlueprint* WidgetBlueprint);

	/*
	Removes View Binding on the WidgetBlueprint

	@param WidgetBlueprint - WidgetBlueprint to use
	@param BindingID - The guid of the binding to remove
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Write"), Category = "MVVM")
	static void RemoveWidgetViewBinding(UWidgetBlueprint* WidgetBlueprint, const FGuid& BindingID);

	/*
	Changes the enabled and compile flag for an existing widget view binding.

	@param WidgetBlueprint - WidgetBlueprint to use
	@param BindingID - The guid of the binding to change
	@param bEnabled - Whether the binding is enabled or disabled by default. The instance may enable the binding at runtime.
	@param bCompile - If false then the binding is visible in the editor, but is not compiled and cannot be used at runtime.
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Write"), Category = "MVVM")
	static void SetWidgetViewBindingEnabled(UWidgetBlueprint* WidgetBlueprint, const FGuid& BindingID, bool bEnabled = true, bool bCompile = true);

	/*
	Sets the binding mode (OneTimeToDestination/OneWayToDestination/TwoWay/OneWayToSource) for an existing view binding.
	Not supported during PIE.

	@param WidgetBlueprint - WidgetBlueprint to use
	@param BindingID - The guid of the binding to change
	@param Mode - New binding mode to apply
	@return true if the mode was applied, false if in PIE, if the MVVM subsystem isn't loaded, or if the
		widget blueprint, view, or binding could not be resolved
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Write"), Category = "MVVM")
	static bool SetBindingMode(UWidgetBlueprint* WidgetBlueprint, const FGuid& BindingID, EMVVMBindingMode Mode);

	/*
	Lists the bindable property paths available on a widget (binding source/destination candidates).
	Names aren't filtered by direction -- a read-only property can't be used as a destination and a
	write-only one can't be used as a source; CreateViewBinding reports that mismatch if it's tried.

	@param WidgetBlueprint - WidgetBlueprint the widget belongs to
	@param Widget - Widget to enumerate bindable properties on
	@return the property names on Widget usable as a view binding source or destination
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Read"), Category = "MVVM")
	static TArray<FString> ListBindableWidgetProperties(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget);

	/*
	Creates a View Binding from the SourceProperty to the Destination property.
	If there is a type mismatch, an existing conversion function will try to be used.

	@param WidgetBlueprint - WidgetBlueprint to use
	@param SourceContext - Source object that contains the source property.
		Can be the following:
		- UWidget: source property is from a widget in the widget blueprint's widgettree
		- UClass: source property is from a widget blueprint's ViewModel
		- Null: source property is from the widget blueprint
	@param SourcePropertyPath - Property to read data from. Contains a dot '.' separated path to the reflected property (path.SubField). Case-sensitive
	@param DestinationContext - Destination object that contains the destination property.
		Can be the following:
		- UWidget: destination property is from a widget in the widget blueprint's widgettree
		- UClass: destination property is from a widget blueprint's ViewModel
		- Null: destination property is from the widget blueprint
	@param DestinationPropertyPath - Property to write data to. Contains a dot '.' separated path to the field (path.subfield)
	@param ConversionName - Optional parameter, name of a conversion function to use if needed. If none is provided, this will be inferred. See ListConversionFunctions
	@return Valid FGuid if the binding was created, otherwise returns an invalid zero-guid
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Write"), Category = "MVVM")
	static FGuid CreateViewBinding(UWidgetBlueprint* WidgetBlueprint, UObject* SourceContext, const FString& SourcePropertyPath, UObject* DestinationContext, const FString& DestinationPropertyPath, FName ConversionName);

	/*
	List Available Conversion functions for a WidgetBlueprint that bind a Source Property to a Destination Property
	@param WidgetBlueprint - WidgetBlueprint to use
	@return the FMVVMViewConversionFunctionDescription for available conversion functions.
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Read"), Category = "MVVM")
	static TArray<FMVVMViewConversionFunctionDescription> ListConversionFunctions(UWidgetBlueprint* WidgetBlueprint);

	/*
	Returns the MVVM View configuration.

	@param WidgetBlueprint - WidgetBlueprint to read configuration from.
	@return the current view configuration
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Read"), Category = "MVVM")
	static FMVVMViewConfig GetWidgetViewConfig(UWidgetBlueprint* WidgetBlueprint);

	/*
	Writes the MVVM View configuration on the WidgetBlueprint's View.

	@param WidgetBlueprint - WidgetBlueprint to write configuration to.
	@param Configuration - New view configuration.
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Write"), Category = "MVVM")
	static void SetWidgetViewConfig(UWidgetBlueprint* WidgetBlueprint, const FMVVMViewConfig& Configuration);

	/*
	List all event bindings currently configured on the WidgetBlueprint's View, along with their context information.
	@param WidgetBlueprint - WidgetBlueprint to use
	@return the descriptions for each existing event binding.
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable, AIAccessMode = "Read"), Category = "MVVM")
	static TArray<FMVVMViewEventBindingDescription> ListWidgetViewEventBindings(UWidgetBlueprint* WidgetBlueprint);


	/*
	Creates a View Event Binding from the EventProperty to the Destination property.

	@param WidgetBlueprint - WidgetBlueprint to use
	@param EventContext - Event object that contains the source property.
		Can be the following:
		- UWidget: source property is from a widget in the widget blueprint's widgettree
		- UClass: source property is from a widget blueprint's ViewModel
		- Null: source property is from the widget blueprint
	@param EventPropertyPath - Event property to listen to. Contains a dot '.' separated path to the reflected property (path.SubField). Case-sensitive
	@param DestinationContext - Destination object that contains the destination property.
		Can be the following:
		- UWidget: destination property is from a widget in the widget blueprint's widgettree
		- UClass: destination property is from a widget blueprint's ViewModel
		- Null: destination property is from the widget blueprint
	@param DestinationPropertyPath - Property modify when event is triggered. Contains a dot '.' separated path to the field (path.subfield)
	@return Valid UMVVMBlueprintViewEvent* if the event was created
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable), Category = "MVVM")
	static UMVVMBlueprintViewEvent* CreateViewEventBinding(UWidgetBlueprint* WidgetBlueprint, UObject* EventContext, const FString& EventPropertyPath, UObject* DestinationContext, const FString& DestinationPropertyPath);

	/*
	List Available Event Properties for a WidgetBlueprint (i.e. a Multicast Delegate)
	@param WidgetBlueprint - WidgetBlueprint to use
	@return the FString property path for the event property.
	*/
	UFUNCTION(BlueprintCallable, meta = (Experimental, AICallable), Category = "MVVM")
	static TArray<FString> ListWidgetViewEvents(UWidgetBlueprint* WidgetBlueprint);

	//~ Begin UToolsetDefinition
	// Hides CreateViewModel (authors a new asset) when the host is restricted.
	virtual TArray<FName> GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End UToolsetDefinition
};
