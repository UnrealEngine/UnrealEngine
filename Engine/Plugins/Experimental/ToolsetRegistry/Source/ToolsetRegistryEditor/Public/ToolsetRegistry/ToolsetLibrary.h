// Copyright Epic Games, Inc. All Rights Reserved. 

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "StructUtils/InstancedStruct.h"

#include "ToolsetRegistry/ToolsetImage.h"

#include "ToolsetLibrary.generated.h"

#define UE_API TOOLSETREGISTRYEDITOR_API

/// Selects whether SetObjectProperties performs container diff-and-recurse logic or
/// emits a single ValueSet for the whole property. Named (rather than bool) so call
/// sites read clearly at the point of use.
UENUM(BlueprintType)
enum class EBypassContainerCheck : uint8
{
	/// Default. Compare incoming JSON against the live container and emit precise
	/// ArrayAdd / ArrayRemove / ArrayClear / ValueSet notifications with element indices.
	No,
	/// Skip container diff logic and emit a single ValueSet for the property, except for a value whose type holds instanced sub-objects,
	/// which is still walked. Use when the receiving object handles a top-level ValueSet instead of per-element events.
	Yes,
};

/// Provides functions that are critical to Python toolset operation but which are not available
/// in and cannot be added to any other BFPL.
UCLASS(BlueprintType, MinimalAPI)
class UToolsetLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/*
	 * Returns the properties of a struct as JSON Schema.
	 * By default only returns user-visible (Blueprint-accessible) properties.
	 *
	 * WARNING: bUserVisiblePropertiesOnly=false bypasses all visibility filtering and returns
	 * every non-deprecated property on the struct. Only use this when you know that all struct
	 * properties should be exposed. For example, DataTable row structs where every field is a
	 * data column regardless of its Blueprint visibility flags.
	 *
	 * @param Struct The struct to extract properties from.
	 * @param bUserVisiblePropertiesOnly When true (default), only Blueprint-accessible properties
	 *        are included. When false, all non-deprecated properties are returned.
	 * @param RootPath Dotted path to the subtree to describe. Empty describes the whole struct. A
	 *        subscript is refused rather than disregarded: it selects one element, which needs an
	 *        instance to select it in, and a schema describes types. Omit it to describe the element
	 *        type - which is what a subscripted path resolved to anyway.
	 * @param MaxDepth Levels below RootPath to describe. Zero or less describes every level.
	 *        Defaults to unbounded here so existing call sites stay byte-identical; the Python
	 *        tool surface defaults to 1 instead, so an agent cannot dump a full schema by
	 *        accident. The two are intentionally different - do not "fix" them into agreement.
	 * @return A JSON Schema formatted string that describes the properties.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API FString ListStructProperties(
		const UStruct* Struct, bool bUserVisiblePropertiesOnly = true,
		const FString& RootPath = TEXT(""), int32 MaxDepth = 0);

	/*
	 * Returns the property names of an object as dotted paths relative to RootPath, one element per property MaxDepth reaches,
	 * parents before children, without types or descriptions. A struct cut by MaxDepth ends in " {...}".
	 *
	 * Container brackets report which subscripts the live container will accept: an index range for
	 * arrays, actual keys for maps, a bare count for sets (which are not indexable), empty brackets
	 * for an empty container, and "[?]" when no instance reaches that position - either because
	 * Object is a UClass or UScriptStruct, or because a container above it was crossed without a
	 * subscript naming one element.
	 *
	 * @param Object The object to list. A UClass or UScriptStruct produces a type-only listing.
	 * @param bUserVisiblePropertiesOnly When true (default), only Blueprint-accessible properties
	 *        are included.
	 * @param RootPath Dotted path to list from. Empty lists the object itself. A container segment
	 *        without a subscript lists its element type, describing the subtree by type alone.
	 * @param NameFilter Regular expression searched, ignoring case, in a property's name and its Keywords metadata. A match
	 *        is listed with its subtree, a non-match only as the prefix of the matching descendants MaxDepth reaches.
	 *        Empty applies no filter.
	 * @param MaxDepth Levels below RootPath to expand. Zero or less expands every level.
	 *        Defaults to unbounded here, matching ListStructProperties; the Python tool surface
	 *        defaults to 1 instead, so an agent cannot dump a whole object tree by accident. The
	 *        two are intentionally different - do not "fix" them into agreement.
	 * @return One path per property reached below RootPath, empty when NameFilter matched nothing MaxDepth reaches.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API TArray<FString> ListObjectPropertyNames(
		const UObject* Object, bool bUserVisiblePropertiesOnly = true,
		const FString& RootPath = TEXT(""), const FString& NameFilter = TEXT(""), int32 MaxDepth = 0);

	/*
	 * Returns the values of the requested properties.
	 * @param Object The object from which to extract properties.
	 * @param PropertyNames The names of the properties to extract.
	 * @return A JSON formatted string that contains the values of the requested properties.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API FString GetObjectProperties(const UObject* Object, const TArray<FName>& PropertyNames);

	/*
	 * Returns a struct as JSON, in the form a tool takes for a parameter of its type.
	 * @param Value The struct to convert.
	 * @return A JSON formatted string of the struct's value.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API FString StructToJson(const FInstancedStruct& Value);

	/*
	 * Sets the values of specific properties in an Object. The whole call is one undo transaction.
	 *
	 * Each value is written on its own, and only once it has converted and differs from the live value.
	 * A refused value is reported and left untouched, an unchanged value is skipped, and neither sends a change notification.
	 * A value is refused when it does not fit the property's type, and when it lies outside the bounds the property
	 * declares: a number outside its ClampMin/ClampMax, text longer than its MaxLength.
	 * An existing instanced sub-object is edited field by field as its own object, a "refPath" repoint counting as a value of its own.
	 * A write that would edit an existing sub-object any other way is refused.
	 *
	 * @param Object The object to modify.
	 * @param PropertiesJson The property names and values in a JSON formatted string.
	 * @param BypassContainerCheck When Yes, container-size change detection is skipped and every property emits a plain
	 *        ValueSet, except a value whose type holds instanced sub-objects.
	 *        Only use this when you know your object can handle top-level ValueSet changes
	 *        instead of expecting individual ArrayAdd/ArrayRemove/ArrayClear change events when resizing containers.
	 * @param PropertyListHint Caller-supplied hint naming the tool that lists valid properties for
	 *        this object, appended to a truncated "(+N more; <hint>)" suggestion when an unknown
	 *        property name is reported. Pass the tool the caller's own clients invoke (e.g.
	 *        "call list_properties for the full list"). Empty omits the suffix.
	 * @return True when every value applied, false when at least one was rejected while the others still applied.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API bool SetObjectProperties(UObject* Object, const FString& PropertiesJson,
		EBypassContainerCheck BypassContainerCheck = EBypassContainerCheck::No,
		const FString& PropertyListHint = TEXT(""));

	/**
	 * C++-only overload that also reports which top-level property names were successfully set.
	 *
	 * OutSetPropertyNames lists the keys whose every value applied, including a key that already held its value.
	 * A key absent from it had at least one value rejected, though its other values may have applied.
	 */
	static UE_API bool SetObjectProperties(UObject* Object, const FString& PropertiesJson,
		TArray<FName>& OutSetPropertyNames,
		EBypassContainerCheck BypassContainerCheck = EBypassContainerCheck::No,
		const FString& PropertyListHint = TEXT(""));

	/*
	 * Returns the list of subclasses that derive from a class.
	 * Uses the Asset Registry to find native and BP subclasses.
	 * @param BaseClass The class to get subclasses from.
	 * @return The list of native and BP classes that derive from the base class.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API TArray<FSoftClassPath> GetDerivedClasses(UClass* BaseClass);

	/*
	 * Returns the list of substructs that derive from a struct.
	 * Iterates all loaded UScriptStruct objects to find matching substructs.
	 * @param BaseStruct The struct to get substructs from.
	 * @return The list of loaded structs that derive from the base struct.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API TArray<UScriptStruct*> GetDerivedStructs(UScriptStruct* BaseStruct);

	/*
	 * Undo the most recent transaction on the global undo stack.
	 *
	 * Companion to UKismetSystemLibrary's BeginTransaction / EndTransaction /
	 * CancelTransaction, which cover starting and finalizing transactions but
	 * stop short of actually reverting them: CancelTransaction only discards
	 * the undo-stack entry without applying the inverse, so any modifications
	 * a partial transaction made to UObjects survive. Used by
	 * programmatic.execute_tool_script to roll back scripts that error out
	 * partway through.
	 *
	 * @param bCanRedo If true, the undone transaction stays on the redo stack.
	 *        If false (default), it is removed entirely so a rolled-back
	 *        script leaves no trace on the undo history.
	 * @return True if a transaction was undone; false if there was nothing to
	 *         undo or the editor is in a state that prevents undo (e.g. saving
	 *         a package, GC running, or no GEditor).
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API bool UndoTransaction(bool bCanRedo = false);

	/*
	 * Returns the number of entries currently undoable on the global undo stack
	 * (queue length minus undo count, i.e. entries above the redo split).
	 *
	 * Snapshotting this around a BeginTransaction / EndTransaction pair lets
	 * a caller tell whether the pair actually committed a record: a transient
	 * transaction (no UObject changes) is silently dropped by UTransBuffer::End,
	 * leaving the count unchanged.
	 *
	 * @return The active undo count, or 0 when there is no editor transaction
	 *         buffer available (e.g. no GEditor).
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API int32 GetActiveUndoCount();

	/*
	 * Returns whether Class may be used, by asking the same global Class Viewer filter the editor's
	 * class pickers and palettes consult. A host that restricts which classes are available registers
	 * that filter; where none is registered there is no filtering and every class is allowed, so this
	 * is a no-op in an unrestricted editor.
	 *
	 * @param Class The class to test.
	 * @return True if the class is allowed, or if no global filter is registered. Returns false without
	 *         raising for an unusable class, so callers can use this to filter a list.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API bool IsClassAllowed(const UClass* Class);

	/*
	 * Returns the root content paths for enabled plugins that have content, e.g. ["/PluginName/"].
	 * Restricted to project-owned plugins, wherever they live on disk, unless bIncludeEngine is
	 * true, in which case engine-owned content plugins are included too.
	 *
	 * @param bIncludeEngine When true, also includes content plugins loaded from the engine.
	 * @return The virtual content root path of each in-scope plugin that has a content directory.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API TArray<FString> GetPluginContentPaths(bool bIncludeEngine = false);

	/*
	 * Returns the known asset roots in the current project: the project's own designated
	 * root plus the content mount of every enabled plugin that has content, including engine plugins.
	 *
	 * @param bRequireVisible Exclude roots that fail the folder-visibility permission list.
	 * @return The asset content root paths, e.g. ["/Game/", "/MyPlugin/"].
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API TArray<FString> GetAssetContentRoots(bool bRequireVisible = false);

	/*
	 * Returns whether FolderPath is a legitimate content location in the current project. If not,
	 * raises a script error listing the valid roots.
	 *
	 * @param FolderPath The asset folder path to validate (e.g. "/Game/Foo").
	 * @param bRequireWritable Also require FolderPath to pass the writable-folder filter.
	 * @return True if FolderPath is valid; false if it was rejected (and a script error raised).
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API bool ValidateAssetPath(const FString& FolderPath, bool bRequireWritable = true);

	/** Native validation without publishing a script error. */
	static UE_API bool TryValidateAssetPath(const FString& FolderPath, bool bRequireWritable, FString& OutError);

	/*
	 * Returns whether Path passes the asset- and folder-visibility permission lists.
	 * Independent of the writable-folder check.
	 *
	 * @param Path The virtual folder or asset path to check (e.g. "/Game/Foo").
	 * @return True if Path is visible.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API bool IsPathVisible(const FString& Path);

	/*
	 * Like ValidateAssetPath, but silent: no root check and no script error on failure.
	 *
	 * @param Path The virtual folder or asset path to check (e.g. "/Game/Foo").
	 * @return True if Path passes the writable-folder filter.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API bool IsPathWritable(const FString& Path);

	/*
	 * Resolves Path to its real content path: collapses ".." and translates a Content Browser
	 * virtual path (e.g. under "/All") to its internal path. Never raises; returns Path unchanged
	 * if it can't resolve further.
	 *
	 * @param Path The virtual or internal path to resolve.
	 * @return The resolved path, or Path unchanged.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API FString ResolveAssetPath(const FString& Path);

	/*
	 * Converts an internal content path to its Content Browser virtual path (the path shown in
	 * the editor UI). For presentation only -- the result may not be valid input to other asset APIs.
	 *
	 * @param Path The internal content path to convert.
	 * @return The virtual path, or Path unchanged if no virtual mapping applies.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static UE_API FString ConvertToVirtualPath(const FString& Path);
};

#undef UE_API
