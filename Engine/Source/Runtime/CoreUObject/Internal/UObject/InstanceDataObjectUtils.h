// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITORONLY_DATA

#include "UObject/PropertyStateTracking.h" // Temporary...

#define UE_API COREUOBJECT_API

class FFieldVariant;
class FProperty;
class FStructuredArchiveRecord;
class UClass;
class UObject;
class UStruct;

namespace UE { class FPropertyPathNameTree; }
namespace UE { class FUnknownEnumNames; }

namespace UE
{

/** Query if InstanceDataObject support is available generally. */
UE_API bool IsInstanceDataObjectSupportEnabled();
/** Query if InstanceDataObject support is enabled for a specific object. */
bool IsInstanceDataObjectSupportEnabled(const UObject* Object);
/** Query if uninitialized alert UI is enabled **/
UE_API bool IsUninitializedAlertUIEnabled();

bool StructContainsLooseProperties(const UStruct* Struct);

UE_API bool IsPropertyLoose(const FProperty* Property);

/** Query if placeholder support is enabled for a specific import class type. */
bool CanCreatePropertyBagPlaceholderTypeForImportClass(const UClass* ImportType);

/** Helper to check if a class is an IDO class. */
UE_API bool IsClassOfInstanceDataObjectClass(const UStruct* Class);

/** Generate a UClass that contains the union of the properties of PropertyTree and OwnerClass. */
UClass* CreateInstanceDataObjectClass(const FPropertyPathNameTree* PropertyTree, const FUnknownEnumNames* EnumNames, UClass* OwnerClass, UObject* Outer);

/** Copy whether each property was set by serialization from one IDO to another. */
void CopyPropertyValueSerializedData(const FFieldVariant& OldField, void* OldDataPtr, const FFieldVariant& NewField, void* NewDataPtr);

/** Returns the IDO for the object if it has one, otherwise returns the object. */
UE_API UObject* ResolveInstanceDataObject(UObject* Object);

} // UE

#undef UE_API

#endif // WITH_EDITORONLY_DATA
