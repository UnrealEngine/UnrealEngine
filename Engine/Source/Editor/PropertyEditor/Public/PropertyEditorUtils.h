// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"
#include "UObject/Object.h"

class IPropertyHandle;

namespace PropertyEditorUtils
{
	/**
	 * Calculates the possible drop-down options for the specified property path
	 * @param	InOutContainers		The container objects to resolve the property path against
	 * @param	InOutPropertyPath	The property path
	 * @param	InOutOptions		The resulting options
	 */
	PROPERTYEDITOR_API void GetPropertyOptions(TArray<UObject*>& InOutContainers, FString& InOutPropertyPath, TArray<TSharedPtr<FString>>& InOutOptions);

	/**
	 * Calculates the possible drop-down options for the specified property path
	 * The resulting option 
	 * @param	InOutContainers		The container objects to resolve the property path against
	 * @param	InOutPropertyPath	The property path
	 * @param	InOutOptions		The resulting options
	 */
	PROPERTYEDITOR_API void GetPropertyOptions(
		TArray<UObject*>& InOutContainers,
		FString& InOutPropertyPath,
		TArray<FString>& OutOptions,
		TArray<FText>* OutDisplayNames);

	/**
	 * Get all allowed and disallowed classes according to meta data
	 * @param	ObjectList			The list of object that owns the property
	 * @param	Property			The FProperty that contains the meta data
	 * @param	AllowedClasses		The list of allowed classes
	 * @param	DisallowedClasses	The list of disallowed classes
	 * @param	bExactClass			Whether subclasses allowed or not
	 * @param	ObjectClass			The class to add to the disallowed classes if there is no allowed classes
	 */
	PROPERTYEDITOR_API void GetAllowedAndDisallowedClasses(const TArray<UObject*>& ObjectList, const FProperty& Property, TArray<const UClass*>& AllowedClasses, TArray<const UClass*>& DisallowedClasses, bool bExactClass, const UClass* ObjectClass = UObject::StaticClass());

	/**
	 * Formats Object as import text for the property handle, for SetValueFromFormattedString or SetPerObjectValues.
	 * @param	PropertyHandle		The handle of the object property, or of an optional of one
	 * @param	Object				The object to set, or null to clear the value
	 */
	PROPERTYEDITOR_API FString FormatObjectValue(const IPropertyHandle& PropertyHandle, const UObject* Object);

	/**
	 * Returns true if an instance of Class can be created without values supplied up front, e.g. by NewObject in the editor.
	 */
	PROPERTYEDITOR_API bool CanConstructObjectOfClass(const UClass* Class);

	/**
	 * Returns the field that keeps Class from being created in the editor: a field with no default value that can't be edited afterwards,
	 * e.g. Amount in damage_profile := class { Amount:float }. Null if there's none, which is always the case for classes that aren't
	 * Verse classes. Abstract classes aren't reported by this; see CanConstructObjectOfClass.
	 */
	PROPERTYEDITOR_API const FProperty* FindBlockingRequiredProperty(const UClass* Class);

	/**
	 * Returns true if Class or one of its subclasses that pickers can list can be created in the editor (see CanConstructObjectOfClass).
	 * Otherwise OutBlockingProperty, if given, receives the first field found that keeps them from being created, or null if none of them has
	 * one (e.g. an abstract class without subclasses). Access specifiers aren't considered.
	 */
	PROPERTYEDITOR_API bool CanConstructClassOrSubclass(const UClass* Class, const FProperty** OutBlockingProperty = nullptr);

	/**
	 * Returns a field of Object that has no default value, can't be edited and hasn't been set, which leaves Object incomplete with no way to
	 * finish it in the editor (e.g. a damage_profile created by an array's "+"). Null if there's none, or if Object doesn't track which
	 * fields are set.
	 */
	PROPERTYEDITOR_API const FProperty* FindUnsetUneditableRequiredProperty(const UObject* Object);

	/**
	 * Returns the class a value of the class property ClassProperty (a TSubclassOf, a soft class path or a Verse subtype) has to derive from or,
	 * when the property has a MustImplement interface, implement. Null if ClassProperty isn't a class property.
	 */
	PROPERTYEDITOR_API const UClass* GetClassPropertyBaseClass(const FProperty& ClassProperty);

	/**
	 * Returns a filter for the classes the class property ClassProperty accepts, the same way the class picker filters them: not hidden or
	 * deprecated, abstract only with AllowAbstract, derived from its meta class, satisfying its MustImplement interface (which, with AllowAbstract,
	 * includes the interface itself) and its Verse concrete and castable requirements.
	 * AllowedClasses, DisallowedClasses and GetAllowedClasses metadata aren't applied; callers apply their own access rules.
	 */
	PROPERTYEDITOR_API TFunction<bool(const UClass& Class)> MakeClassPropertyFilter(const FProperty& ClassProperty);

	/** 
	 * Metadata key for specifying that the property editor's class picker should include the root Object 
	 * type (/Script/CoreUObject.Object) in the displayed list of classes. By default Object is filtered out.
	 * This metadata key has no value, behavior is determined by its presence or absence, e.g.:
	 * 
	 * UPROPERTY(meta=(ShowObjectRootClass))
	 * TSoftClassPtr<UObject> Value;
	 */
	extern const FLazyName ShowObjectRootClassKey;
}
