// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/PropertyBag.h"

#include "PropertyBindingTypes.generated.h"

PROPERTYBINDINGUTILS_API DECLARE_LOG_CATEGORY_EXTERN(LogPropertyBindingUtils, Warning, All);

UENUM()
enum class UE_DEPRECATED(5.6, "Use EPropertyBindingPropertyAccessType instead") EPropertyBindingAccessType : uint8
{
	Offset,			// Access node is a simple basePtr + offset
	Object,			// Access node needs to dereference an object at its current address
	WeakObject,		// Access is a weak object
	SoftObject,		// Access is a soft object
	ObjectInstance,	// Access node needs to dereference an object of specific type at its current address
	StructInstance,	// Access node needs to dereference an instanced struct of specific type at its current address
	IndexArray,		// Access node indexes a dynamic array
};

UENUM()
enum class EPropertyBindingPropertyAccessType : uint8
{
	Offset,			// Access node is a simple basePtr + offset
	Object,			// Access node needs to dereference an object at its current address
	WeakObject,		// Access is a weak object
	SoftObject,		// Access is a soft object
	ObjectInstance,	// Access node needs to dereference an object of specific type at its current address
	StructInstance,	// Access node needs to dereference an instanced struct of specific type at its current address
	IndexArray,		// Access node indexes a dynamic array
};

namespace UE::PropertyBinding
{

/** Enum describing property compatibility */
enum class EPropertyCompatibility : uint8
{
	/** Properties are incompatible */
	Incompatible,
	/** Properties are directly compatible */
	Compatible,
	/** Properties can be copied with a simple type promotion */
	Promotable,
};

/** Struct of parameters used to create a property in a property bag. */
struct FPropertyCreationDescriptor
{
	/** Property Bag Description of the Property to Create */
	FPropertyBagPropertyDesc PropertyDesc;

	/** Optional: property to copy into the new created property */
	const FProperty* SourceProperty = nullptr;

	/** Optional: container address of the property to copy */
	const void* SourceContainerAddress = nullptr;
};

/** @return how properties are compatible for copying. */
PROPERTYBINDINGUTILS_API EPropertyCompatibility GetPropertyCompatibility(const FProperty* FromProperty, const FProperty* ToProperty);

/**
 * Helper function to
 * 1. Generate unique names for the incoming property descriptors (to avoid changing the existing properties in the property bag)
 * 2. Add uniquely named properties to the property bag
 * 3. Attempt to copy values from the Source Property / Address og the property descriptors.
 */
PROPERTYBINDINGUTILS_API void CreateUniquelyNamedPropertiesInPropertyBag(TArrayView<FPropertyCreationDescriptor> InOutCreationDescs, FInstancedPropertyBag& OutPropertyBag);

} // UE::PropertyBinding

