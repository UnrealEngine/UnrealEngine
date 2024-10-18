// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/PropertyStateTracking.h"

#if WITH_EDITORONLY_DATA

#include "Serialization/StructuredArchive.h"
#include "UObject/Class.h"

namespace UE
{

bool ActivateTrackingPropertyValueInitialized(const UStruct* Struct, void* Data)
{
	return Struct->ActivateTrackingPropertyValueFlag(EPropertyValueFlags::Initialized, Data);
}

bool IsTrackingPropertyValueInitialized(const UStruct* Struct, const void* Data)
{
	return Struct->IsTrackingPropertyValueFlag(EPropertyValueFlags::Initialized, Data);
}

bool IsPropertyValueInitialized(const UStruct* Struct, const void* Data, const FProperty* Property, int32 ArrayIndex)
{
	return Struct->HasPropertyValueFlag(EPropertyValueFlags::Initialized, Data, Property, ArrayIndex);
}

void SetPropertyValueInitialized(const UStruct* Struct, void* Data, const FProperty* Property, int32 ArrayIndex)
{
	Struct->SetPropertyValueFlag(EPropertyValueFlags::Initialized, /*bValue*/ true, Data, Property, ArrayIndex);
}

void ClearPropertyValueInitialized(const UStruct* Struct, void* Data, const FProperty* Property, int32 ArrayIndex)
{
	Struct->SetPropertyValueFlag(EPropertyValueFlags::Initialized, /*bValue*/ false, Data, Property, ArrayIndex);
}

void ResetPropertyValueInitialized(const UStruct* Struct, void* Data)
{
	Struct->ResetPropertyValueFlags(EPropertyValueFlags::Initialized, Data);
}

void SerializePropertyValueInitialized(const UStruct* Struct, void* Data, FStructuredArchiveRecord Record)
{
	Struct->SerializePropertyValueFlags(EPropertyValueFlags::Initialized, Data, Record, TEXT("PropertyValueInitializedFlags"));
}

bool ActivateTrackingPropertyValueSerialized(const UStruct* Struct, void* Data)
{
	return Struct->ActivateTrackingPropertyValueFlag(EPropertyValueFlags::Serialized, Data);
}

bool IsTrackingPropertyValueSerialized(const UStruct* Struct, const void* Data)
{
	return Struct->IsTrackingPropertyValueFlag(EPropertyValueFlags::Serialized, Data);
}

void MarkPropertyValueSerialized(const UStruct* Struct, void* Data, const FProperty* Property, int32 ArrayIndex)
{
	Struct->SetPropertyValueFlag(EPropertyValueFlags::Serialized, /*bValue*/ true, Data, Property, ArrayIndex);
}

bool WasPropertyValueSerialized(const UStruct* Struct, const void* Data, const FProperty* Property, int32 ArrayIndex)
{
	return Struct->HasPropertyValueFlag(EPropertyValueFlags::Serialized, Data, Property, ArrayIndex);
}

} // UE

#endif // WITH_EDITORONLY_DATA
