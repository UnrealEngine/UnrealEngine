// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolsetDefinition.h"

#include "ObjectToolset.generated.h"

/**
 * Inspects and modifies the properties of Unreal Objects and Classes, including those defined by
 * Blueprints, and discovers classes and subclasses.
 */
UCLASS(BlueprintType, MinimalAPI)
class UObjectToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Finds all subclasses of a given class.
	 * @param BaseClass The class to search subclasses of.
	 * @param ClassName Optional case-insensitive substring filter on the class path.
	 * @return The subclasses matching the filter.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "ObjectToolset")
	static TArray<FSoftClassPath> SearchSubclasses(UClass* BaseClass, const FString& ClassName = TEXT(""));

	/**
	 * Returns the class of an Unreal object, resolving a Blueprint to its generated class and
	 * returning a class unchanged.
	 * @param Instance The object instance to query.
	 * @return The class of the object.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "ObjectToolset")
	static UClass* GetClass(UObject* Instance);

	/**
	 * Returns the properties on an object: names by default, or a JSON Schema with types and
	 * descriptions when bGenerateSchema is set.
	 *
	 * Names nest in braces. A struct whose children were not expanded shows as "Name {...}". A
	 * container's bracket reports its occupancy: "[0..2]" for array indices, ["Alpha", "Beta"]
	 * for map keys, a bare count for a set (which is not indexable), "[]" when empty, and "[?]"
	 * when no instance reached that position. Narrow a range or a key list to one entry before
	 * passing it to GetProperties or SetProperties; a set's count, "[]" and "[?]" carry no legal
	 * subscript.
	 *
	 * Occupancy is only reported where an instance reaches the property, so listing below a
	 * container reports "[?]" rather than one element's counts standing in for the rest.
	 * Subscript that container in Root to get real occupancy under it.
	 *
	 * An object reference is a leaf: to list the object it points at, such as a component, pass that object as Instance.
	 *
	 * @param Instance The object to query.
	 * @param Root Dotted path to list from. Empty lists the object itself. A container segment
	 *        may carry a subscript to select one element, which requires an instance to address
	 *        it in; without one it lists the element type, describing everything below it by
	 *        type alone.
	 * @param NameFilter Regular expression searched, ignoring case, in a property's name and its Keywords metadata. A match
	 *        lists whole, with non-matching ancestors kept only as its path. Only properties MaxDepth reaches are searched,
	 *        so pass MaxDepth 0 to search every level. Names listing only. Empty applies no filter.
	 * @param MaxDepth Levels below Root to expand. Zero or less expands every level. Defaults to
	 *        one here so an agent cannot dump a whole object tree by accident.
	 * @param bGenerateSchema Return a JSON Schema with each property's type and description
	 *        instead of names. Much larger, so prefer the names listing to find a property and
	 *        set this only when the types are needed. A schema describes types rather than an
	 *        instance, so Root cannot carry a subscript in this mode.
	 * @return The property names, one line per direct child of the root, empty when nothing matches NameFilter; or a
	 *         JSON Schema string when bGenerateSchema is set.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "ObjectToolset")
	static FString ListProperties(UObject* Instance, const FString& Root = TEXT(""), const FString& NameFilter = TEXT(""),
		int32 MaxDepth = 1, bool bGenerateSchema = false);

	/**
	 * Returns the values of one or more properties on an object.
	 * @param Instance The object to query.
	 * @param Properties The names or dotted paths of the properties to query, such as
	 *        "BodyInstance.MassInKgOverride" or "OverrideMaterials[0]". Results are keyed by the
	 *        path as written.
	 * @return A JSON formatted string of the properties and their values.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "ObjectToolset")
	static FString GetProperties(UObject* Instance, const TArray<FName>& Properties);

	/**
	 * Sets the values of properties on an object.
	 * @param Instance The object with the property.
	 * @param Values A JSON formatted string of the properties to set and their values. Keys may
	 *        be names or dotted paths, such as {"BodyInstance.MassInKgOverride": 2.0} or
	 *        {"OverrideMaterials[0]": ...}. A subscript addresses an existing element; set the
	 *        whole container to add or remove elements. For an instanced sub-object property
	 *        that already has a value, its fields can be set directly with no extra wrapping. To
	 *        point it at a different existing object or a new instance of another class instead,
	 *        wrap the fields as {"refPath": ..., <fields>} naming that object's path or a class.
	 *        Set refPath to null and omit properties to clear it.
	 * @return True if the property was set. False otherwise.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ObjectToolset")
	static bool SetProperties(UObject* Instance, const FString& Values);

	/**
	 * Resets one or more properties on an object to their default values, removing any
	 * per-instance overrides.
	 * @param Instance The object with the properties to reset.
	 * @param Properties The names or dotted paths of the properties to reset to their defaults.
	 * @return True if all properties were reset. False otherwise.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ObjectToolset")
	static bool ResetProperties(UObject* Instance, const TArray<FName>& Properties);

private:
	/** Returns the CDO when Instance is a Blueprint, otherwise returns Instance unchanged. */
	static UObject* GetInstanceObject(UObject* Instance);

	/**
	 * Returns whether a write to Object is allowed, raising if Object is class default data that a
	 * Blueprint does not own.
	 *
	 * Writing a CDO or archetype is how Blueprint defaults are edited, so a Blueprint's CDO and the
	 * component templates and default subobjects under it are allowed. Every other class's defaults
	 * (native, Python or Verse) change every object of that class created afterwards and cannot be
	 * saved with the project, so they are refused. Config-backed settings objects are CDOs as well,
	 * but they go through ConfigSettingsToolset, which does not call this.
	 */
	static bool RequireBlueprintOwnedTemplate(const UObject* Object);

	friend class FObjectToolsetSpec;
};
