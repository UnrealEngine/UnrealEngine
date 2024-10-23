// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITORONLY_DATA

#include "Containers/ContainersFwd.h"
#include "Templates/SharedPointerFwd.h"

class FName;
class FProperty;
class FStructuredArchiveRecord;
class UEnum;
class UObject;
class UStruct;
namespace UE { class FPropertyPathNameTree; }
namespace UE { class FPropertyTypeName; }

#define UE_API COREUOBJECT_API

#ifndef PROPERTY_INIT_STATE_TRACKING_ENABLE_DEFAULT
	#define PROPERTY_INIT_STATE_TRACKING_ENABLE_DEFAULT 1
#endif

namespace UE
{

// A property is initialized if it has a value set on it.
// A property may be uninitialized if it has no default and has never been set.
// A property may be uninitialized if it is an unknown property in an InstanceDataObject (IDO)
// and has no value on a particular instance or has had its value unset while being fixed up.

/** Try to activate tracking of property value initialization for the struct. */
UE_API bool ActivateTrackingPropertyValueInitialized(const UStruct* Struct, void* Data);
/** Query whether property value initialization is being tracked for the struct. */
UE_API bool IsTrackingPropertyValueInitialized(const UStruct* Struct, const void* Data);
/** Query whether the property value is initialized for a property in the struct. */
UE_API bool IsPropertyValueInitialized(const UStruct* Struct, const void* Data, const FProperty* Property, int32 ArrayIndex = 0);
/** Set the flag that the property value is initialized for a property in the struct. */
UE_API void SetPropertyValueInitialized(const UStruct* Struct, void* Data, const FProperty* Property, int32 ArrayIndex = 0);
/** Clear the flag that the property value is initialized for a property in the struct. */
UE_API void ClearPropertyValueInitialized(const UStruct* Struct, void* Data, const FProperty* Property, int32 ArrayIndex = 0);
/** Reset the property value initialized flags for every property in the struct. */
UE_API void ResetPropertyValueInitialized(const UStruct* Struct, void* Data);
/** Serialize the property value initialized flags for every property in the struct. */
UE_API void SerializePropertyValueInitialized(const UStruct* Struct, void* Data, FStructuredArchiveRecord Record);

// A property is serialized if a value was loaded into it during serialization.
// A property may be initialized without having been serialized because a template object provided a default.
// A property may be serialized without being initialized if its value was removed following serialization.

/** Try to activate tracking of property value serialization for the struct. */
bool ActivateTrackingPropertyValueSerialized(const UStruct* Struct, void* Data);
/** Query whether property value serialization is being tracked for the struct. */
bool IsTrackingPropertyValueSerialized(const UStruct* Struct, const void* Data);
/** Set the flag that the property value was deserialized for a property in the struct. */
void MarkPropertyValueSerialized(const UStruct* Struct, void* Data, const FProperty* Property, int32 ArrayIndex = 0);
/** Query whether the property value was deserialized for a property in a struct. */
bool WasPropertyValueSerialized(const UStruct* Struct, const void* Data, const FProperty* Property, int32 ArrayIndex = 0);

/**
 * A tree of unknown properties found during serialization. Used with bTrackUnknownProperties.
 */
class FUnknownPropertyTree
{
public:
	/** Constructs an accessor for the unknown property tree of the owner. */
	explicit FUnknownPropertyTree(const UObject* Owner);

	/** Finds the existing unknown property path name tree for the owner. */
	TSharedPtr<FPropertyPathNameTree> Find() const;

	/** Finds the existing unknown property path name tree for the owner or creates one. */
	TSharedPtr<FPropertyPathNameTree> FindOrCreate();

	/** Destroys the unknown property path name tree for the owner if it has one. */
	void Destroy();

private:
	const UObject* Owner = nullptr;
};

/**
 * A record of unknown enumerator names found during serialization. Used with bTrackUnknownEnumNames.
 */
class FUnknownEnumNames
{
public:
	/** Constructs an accessor for the unknown enum names of the owner. */
	explicit FUnknownEnumNames(const UObject* Owner);

	/**
	 * Adds an unknown enumerator name within an enum type.
	 *
	 * @param Enum The enum associated with the unknown enumerator. May be null or the wrong type.
	 * @param EnumTypeName The type name of the enum associated with the unknown enumerator.
	 * @param EnumValueName The name of the unknown enumerator.
	 * @note At least one of Enum and EnumTypeName must be valid.
	 */
	void Add(const UEnum* Enum, FPropertyTypeName EnumTypeName, FName EnumValueName);

	/**
	 * Finds unknown enumerator names associated with an enum type.
	 *
	 * @param EnumTypeName The type name of the enum containing the unknown names to find.
	 * @param OutNames Array to assign the unknown names to. Empty on return if no names are found.
	 * @param bOutHasFlags Assigned to true if the enum is known to have flags, otherwise false.
	 */
	void Find(FPropertyTypeName EnumTypeName, TArray<FName>& OutNames, bool& bOutHasFlags) const;

	/** True if there are no unknown enumerator names tracked for the owner. */
	bool IsEmpty() const;

	/** Destroys the unknown property enum names for the owner if it has any. */
	void Destroy();

private:
	const UObject* Owner = nullptr;
};

} // UE

#undef UE_API

#endif // WITH_EDITORONLY_DATA
