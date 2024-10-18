// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITORONLY_DATA

class FProperty;
class FStructuredArchiveRecord;
class UStruct;

#define UE_API COREUOBJECT_API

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

} // UE

#undef UE_API

#endif // WITH_EDITORONLY_DATA
