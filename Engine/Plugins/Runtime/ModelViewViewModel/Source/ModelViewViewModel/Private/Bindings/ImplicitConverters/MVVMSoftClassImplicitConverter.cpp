// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Bindings/ImplicitConverters/MVVMSoftClassImplicitConverter.h"

#include "UObject/Class.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

bool FMVVMSoftClassImplicitConverter::CanConvertImplicitly(const FProperty* Source, const FProperty* Destination)
{
	const FClassProperty* SourceClassProperty = CastField<const FClassProperty>(Source);
	const FSoftClassProperty* DestinationSoftClassProperty = CastField<const FSoftClassProperty>(Destination);
	if (SourceClassProperty == nullptr || DestinationSoftClassProperty == nullptr)
	{
		return false;
	}

	UClass* SourceMetaClass = SourceClassProperty->MetaClass;
	UClass* DestinationMetaClass = DestinationSoftClassProperty->MetaClass;
	if (SourceMetaClass == nullptr || DestinationMetaClass == nullptr)
	{
		return false;
	}

	// Source must be at least as specific as the destination (covariant), matching how MVVM
	// validates regular FObjectProperty -> FObjectProperty bindings.
	return SourceMetaClass->IsChildOf(DestinationMetaClass);
}

void FMVVMSoftClassImplicitConverter::ConvertImplicitly(const FProperty* Source, const FProperty* Destination, void* Data)
{
	const FClassProperty* SourceClassProperty = CastField<const FClassProperty>(Source);
	const FSoftClassProperty* DestinationSoftClassProperty = CastField<const FSoftClassProperty>(Destination);
	if (SourceClassProperty == nullptr || DestinationSoftClassProperty == nullptr || Data == nullptr)
	{
		return;
	}

	// Read the source TSubclassOf through the property so TObjectPtr handle resolution applies;
	// its trivially destructible storage needs no destructor call before the placement-new.
	static_assert(sizeof(TSoftClassPtr<UObject>) == sizeof(FSoftObjectPtr), "TSoftClassPtr layout no longer matches FSoftObjectPtr; this converter needs to be updated.");
	UClass* SourceClass = Cast<UClass>(SourceClassProperty->GetObjectPropertyValue(Data));
	// The buffer now holds a non-trivially-destructible FSoftObjectPtr; callers must destroy the
	// temporary as the destination type after a conversion has run.
	new (Data) FSoftObjectPtr(SourceClass);
}
