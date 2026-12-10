// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseSimulationAttribConfig.h"

#if WITH_EDITOR
#include "ISolarisEditorModule.h"
#include "UObject/UObjectIterator.h"
#include "VerseVM/VVMVerseClass.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseSimulationAttribConfig)

bool UVerseSimulationAttribConfig::IsAllowedEditableProperty(const FProperty* Property, bool bIsTuple, TArray<FString>& OutErrorMessages)
{
	bool bAllowed = true;

	if (const UVerseSimulationAttribConfig* Config = GetDefault<UVerseSimulationAttribConfig>())
	{
		bAllowed &= Config->PassesTupleFilter(bIsTuple, OutErrorMessages);
		bAllowed &= Config->PassesArrayFilter(Property, OutErrorMessages);
		bAllowed &= Config->PassesPropertyFilter(Property, OutErrorMessages);
		bAllowed &= Config->PassesObjectPropertyFilter(Property, OutErrorMessages);
	}

	return bAllowed;
}

bool UVerseSimulationAttribConfig::PassesTupleFilter(bool bIsTuple, TArray<FString>& OutErrorMessages) const
{
	bool bPassesFilter = !bIsTuple || bAllowTuples;

	if (!bPassesFilter)
	{
		OutErrorMessages.Add(TEXT("The editable attribute does not yet support tuples"));
	}

	return bPassesFilter;
}

bool UVerseSimulationAttribConfig::PassesArrayFilter(const FProperty* Property, TArray<FString>& OutErrorMessages) const
{
	if (!bAllowMultidimensionalArrays)
	{
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			if (CastField<FArrayProperty>(ArrayProperty->Inner) != nullptr)
			{
				OutErrorMessages.Add(TEXT("The editable attribute does not yet support multidimensional arrays"));
				return false;
			}
		}
	}

	return true;
}

bool UVerseSimulationAttribConfig::PassesPropertyFilter(const FProperty* Property, TArray<FString>& OutErrorMessages) const
{
	if (!bFilterProperties)
	{
		return true;
	}

	bool bPassesFilter = false;

	// First check if any parent is allowed
	for (const FName& AllowedPropertyName : AllowedEditablePropertyNames)
	{
		if (FFieldClass** AllowedProperty = FFieldClass::GetNameToFieldClassMap().Find(AllowedPropertyName))
		{
			if (Property->GetClass()->IsChildOf(*AllowedProperty))
			{
				bPassesFilter = true;
				break;
			}
		}
	}

	// Then check if disallowed by a child of the allowed parent
	if (bPassesFilter)
	{
		for (const FName& DisallowedPropertyName : DisallowedEditablePropertyNames)
		{
			if (FFieldClass** DisallowedProperty = FFieldClass::GetNameToFieldClassMap().Find(DisallowedPropertyName))
			{
				if (Property->GetClass()->IsChildOf(*DisallowedProperty))
				{
					bPassesFilter = false;
					break;
				}
			}
		}
	}

	if (!bPassesFilter)
	{
		OutErrorMessages.Add(FString::Printf(TEXT("The editable attribute does not yet support properties of this type: %s"), *Property->GetClass()->GetName()));
	}

	return bPassesFilter;
}

bool UVerseSimulationAttribConfig::PassesObjectPropertyFilter(const FProperty* Property, TArray<FString>& OutErrorMessages) const
{
	if (!bFilterObjectProperties)
	{
		return true;
	}

	if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
	{
		for (const FSoftClassPath& DisallowedClassPath : DisallowedObjectPropertyClasses)
		{
			if (UClass* DisallowedClass = DisallowedClassPath.TryLoadClass<UObject>())
			{
				if (ObjectProperty->PropertyClass->IsChildOf(DisallowedClass))
				{
					OutErrorMessages.Add(FString::Printf(TEXT("The editable attribute does not yet support classes of this type: %s"), *ObjectProperty->PropertyClass->GetName()));
					return false;
				}
			}
		}
	}

	return true;
}

#if WITH_EDITOR
TArray<UClass*> UVerseSimulationAttribConfig::GetAllowedClassesForClassPicker()
{
	TArray<UClass*> ClassList;

	// First check for internal dev permissions. If enabled we can return an empty list
	// signaling all types are allowed
	const ISolarisEditorModule& SolarisEditorModule = ISolarisEditorModule::Get();
	if (SolarisEditorModule.GetHasEpicDeveloperPermission())
	{
		return ClassList;
	}

	// Otherwise filter out all epic internal constructor types from showing in a class picker
	for (TObjectIterator<UVerseClass> ClassIterator; ClassIterator; ++ClassIterator)
	{
		UVerseClass* VerseClass = *ClassIterator;
		if (!VerseClass || VerseClass->IsEpicInternal())
		{
			continue;
		}
		ClassList.Add(VerseClass);
	}
	return ClassList;
}
#endif // WITH_EDITOR
