//  Copyright Epic Games, Inc. All Rights Reserved.

#include "Overrides/OverrideStatusSubject.h"

#include "PropertyPath.h"

#define LOCTEXT_NAMESPACE "OverrideStatusSubject"

FOverrideStatusSubject::FOverrideStatusSubject(const TArray<TWeakObjectPtr<const UObject>>& InObjects,
	const TSharedPtr<const FPropertyPath>& InPropertyPath, const FName& InCategory)
	: Objects(InObjects)
	, PropertyPath(InPropertyPath)
	, Category(InCategory)
{
}

FOverrideStatusSubject::FOverrideStatusSubject(const TWeakObjectPtr<const UObject>& InObject,
	const TSharedPtr<const FPropertyPath>& InPropertyPath, const FName& InCategory)
	: Objects({InObject})
	, PropertyPath(InPropertyPath)
	, Category(InCategory)
{
}

FOverrideStatusSubject::FOverrideStatusSubject(const UObject* InObject, const TSharedPtr<const FPropertyPath>& InPropertyPath,
	const FName& InCategory)
	: Objects({TWeakObjectPtr<const UObject>(InObject)})
	, PropertyPath(InPropertyPath)
	, Category(InCategory)
{
}

bool FOverrideStatusSubject::IsValid() const
{
	for(const TWeakObjectPtr<const UObject>& Object : Objects)
	{
		if(!Object.IsValid())
		{
			return false;
		}
	}
	return !Objects.IsEmpty();
}

int32 FOverrideStatusSubject::Num() const
{
	return Objects.Num();
}

const UObject* FOverrideStatusSubject::operator[](int32 InIndex) const
{
	if(Objects[InIndex].IsValid())
	{
		return Objects[InIndex].Get();
	}
	return nullptr;
}

bool FOverrideStatusSubject::HasPropertyPath() const
{
	return PropertyPath.IsValid();
}

const TSharedPtr<const FPropertyPath>& FOverrideStatusSubject::GetPropertyPath() const
{
	return PropertyPath;
}

const FString& FOverrideStatusSubject::GetPropertyPathString(const TCHAR* Separator) const
{
	if(!PropertyPath.IsValid())
	{
		static const FString EmptyString;
		return EmptyString;
	}
	
	if(LastSeparator.IsSet() && LastPropertyPathString.IsSet())
	{
		if(LastSeparator->Equals(Separator))
		{
			return LastPropertyPathString.GetValue();
		}
	}
	
	LastSeparator = FString(Separator);
	LastPropertyPathString = PropertyPath->ToString(Separator);
	return LastPropertyPathString.GetValue();
}

bool FOverrideStatusSubject::HasCategory() const
{
	return !Category.IsNone();
}

const FName& FOverrideStatusSubject::GetCategory() const
{
	return Category;
}

bool FOverrideStatusSubject::Contains(const UObject* InObject) const
{
	for(const TWeakObjectPtr<const UObject>& Object : Objects)
	{
		if(Object.IsValid())
		{
			if(Object.Get() == InObject)
			{
				return true;
			}
		}
	}
	return false;
}

int32 FOverrideStatusSubject::Find(const UObject* InObject) const
{
	for(int32 Index = 0; Index < Objects.Num(); Index++)
	{
		const TWeakObjectPtr<const UObject>& Object = Objects[Index];
		if(Object.IsValid())
		{
			if(Object.Get() == InObject)
			{
				return Index;
			}
		}
	}
	return INDEX_NONE;
}

#undef LOCTEXT_NAMESPACE
