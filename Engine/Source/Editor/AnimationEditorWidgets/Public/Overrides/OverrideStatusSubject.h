//  Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointerFwd.h"
#include "SOverrideStatusWidget.h"

class FPropertyPath;
struct FOverrideStatusSubject;

DECLARE_DELEGATE_RetVal_OneParam(bool, FOverrideStatus_CanCreateWidget, const FOverrideStatusSubject&);
DECLARE_DELEGATE_RetVal_OneParam(EOverrideWidgetStatus::Type, FOverrideStatus_GetStatus, const FOverrideStatusSubject&);
DECLARE_DELEGATE_RetVal_TwoParams(FReply, FOverrideStatus_OnWidgetClicked, const FOverrideStatusSubject&, EOverrideWidgetStatus::Type);
DECLARE_DELEGATE_RetVal_TwoParams(TSharedRef<SWidget>, FOverrideStatus_OnGetMenuContent, const FOverrideStatusSubject&, EOverrideWidgetStatus::Type);
DECLARE_DELEGATE_RetVal_OneParam(FReply, FOverrideStatus_AddOverride, const FOverrideStatusSubject&);
DECLARE_DELEGATE_RetVal_OneParam(FReply, FOverrideStatus_ClearOverride, const FOverrideStatusSubject&);
DECLARE_DELEGATE_RetVal_OneParam(FReply, FOverrideStatus_ResetToDefault, const FOverrideStatusSubject&);
DECLARE_DELEGATE_RetVal_OneParam(bool, FOverrideStatus_ValueDiffersFromDefault, const FOverrideStatusSubject&);

/**
 * The subject of an override status (widget).
 * To support multi selection the subject is represented by an array of objects and a property path.
 * This class also offers helper template functions to facilitate the interaction between the list
 * of subject object and the user interface layer.
 */
struct ANIMATIONEDITORWIDGETS_API FOverrideStatusSubject
{
public:
	FOverrideStatusSubject(const TArray<TWeakObjectPtr<const UObject>>& InObjects, const TSharedPtr<const FPropertyPath>& InPropertyPath, const FName& InCategory);
	FOverrideStatusSubject(const TWeakObjectPtr<const UObject>& InObject, const TSharedPtr<const FPropertyPath>& InPropertyPath = nullptr, const FName& InCategory = NAME_None);
	FOverrideStatusSubject(const UObject* InObject, const TSharedPtr<const FPropertyPath>& InPropertyPath = nullptr, const FName& InCategory = NAME_None);

	// returns true if any of the objects within the subject is still valid
	bool IsValid() const;

	// returns the number of objects
	int32 Num() const;

	// array access operator 
	const UObject* operator [](int32 InIndex) const;

	// range access
	TArray<TWeakObjectPtr<const UObject>>::RangedForConstIteratorType begin() const { return Objects.begin(); }
	TArray<TWeakObjectPtr<const UObject>>::RangedForConstIteratorType end() const { return Objects.end(); }

	// returns true if this subject contains a property path
	bool HasPropertyPath() const;

	// getter for the property path
	const TSharedPtr<const FPropertyPath>& GetPropertyPath() const;

	// getter for the propery path string (uses a cache inside and is faster than GetPropertyPath()->ToString())
	const FString& GetPropertyPathString(const TCHAR* Separator = TEXT("->")) const;

	// returns true if this subject is linked to a category
	bool HasCategory() const;

	// getter for category
	const FName& GetCategory() const;

	// returns true if a given object is part of the subject
	bool Contains(const UObject* InObject) const;

	// returns true if the subject contains an object of type ObjectType
	template<typename ObjectType>
	bool Contains() const
	{
		for(int32 Index = 0; Index < Num(); Index++)
		{
			if(Cast<ObjectType>(operator[](Index)))
			{
				return true;
			}
		}
		return false;
	}

	// returns true if the subject contains an object matching the given predicate
	template<typename ObjectType = UObject>
	bool Contains(TFunction<bool(const ObjectType*)> InMatchPredicate) const
	{
		for(int32 Index = 0; Index < Num(); Index++)
		{
			if(const ObjectType* CastObject = Cast<ObjectType>(operator[](Index)))
			{
				if(InMatchPredicate(CastObject))
				{
					return true;
				}
			}
		}
		return false;
	}

	// returns the index of a given object or INDEX_NONE
	int32 Find(const UObject* InObject) const;

	// returns the index of a given object or INDEX_NONE,
	// the match is determined based on the given predicate 
	template<typename ObjectType = UObject>
	int32 Find(TFunction<bool(const ObjectType*)> InMatchPredicate) const
	{
		for(int32 Index = 0; Index < Num(); Index++)
		{
			if(const ObjectType* CastObject = Cast<ObjectType>(operator[](Index)))
			{
				if(InMatchPredicate(CastObject))
				{
					return true;
				}
			}
		}
		return false;
	}

	// executes a given predicate for each object in the subject
	template<typename ObjectType = UObject>
	void ForEach(TFunction<void(const ObjectType*)> InPerObjectPredicate) const
	{
		for(int32 Index = 0; Index < Num(); Index++)
		{
			if(const ObjectType* CastObject = Cast<ObjectType>(operator[](Index)))
			{
				InPerObjectPredicate(CastObject);
			}
		}
	}

	// returns the first valid value for a given predicate (or an unset TOptional). each object in the subject
	// is interrogated for using the predicate and can return a TOptional indicating success.
	template<typename ValueType, typename ObjectType = UObject>
	TOptional<ValueType> GetFirstValue(TFunction<TOptional<ValueType>(const ObjectType*)> InGetValuePerObjectPredicate) const
	{
		for(int32 Index = 0; Index < Num(); Index++)
		{
			if(const ObjectType* CastObject = Cast<ObjectType>(operator[](Index)))
			{
				const TOptional<ValueType> SingleValue = InGetValuePerObjectPredicate(CastObject);
				if(SingleValue.IsSet())
				{
					return SingleValue;
				}
			}
		}
		return TOptional<ValueType>();
	}

	// returns a common for a given predicate (or an unset TOptional). each object in the subject
	// is interrogated for using the predicate and can return a TOptional indicating success.
	// if the value matches for all objects the value will be returned as a set TOptional, otherwise
	// an unset TOptional will be returned.
	template<typename ValueType, typename ObjectType = UObject>
	TOptional<ValueType> GetCommonValue(TFunction<TOptional<ValueType>(const ObjectType*)> InGetValuePerObjectPredicate) const
	{
		TOptional<ValueType> Result;
		for(int32 Index = 0; Index < Num(); Index++)
		{
			if(const ObjectType* CastObject = Cast<ObjectType>(operator[](Index)))
			{
				const TOptional<ValueType> SingleValue = InGetValuePerObjectPredicate(CastObject);
				if(SingleValue.IsSet())
				{
					if(Result.IsSet())
					{
						if(Result.GetValue() != SingleValue)
						{
							Result.Reset();
							break;
						}
					}
					else
					{
						Result = SingleValue;
					}
				}
			}
		}
		return Result;
	}

	// returns the status provided by the subject's objects or an empty TOptional if it varies across objects
	template<typename ObjectType = UObject>
	TOptional<EOverrideWidgetStatus::Type> GetStatus(TFunction<TOptional<EOverrideWidgetStatus::Type>(const ObjectType*)> InGetValuePerObjectPredicate) const
	{
		return GetCommonValue<EOverrideWidgetStatus::Type, ObjectType>(InGetValuePerObjectPredicate);
	}

private:
	TArray<TWeakObjectPtr<const UObject>> Objects;
	TSharedPtr<const FPropertyPath> PropertyPath;
	FName Category;
	
	mutable TOptional<FString> LastSeparator;
	mutable TOptional<FString> LastPropertyPathString;
};
