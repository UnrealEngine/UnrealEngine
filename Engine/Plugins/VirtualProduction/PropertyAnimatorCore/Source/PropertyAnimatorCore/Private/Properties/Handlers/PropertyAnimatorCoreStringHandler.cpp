// Copyright Epic Games, Inc. All Rights Reserved.

#include "Properties/Handlers/PropertyAnimatorCoreStringHandler.h"

bool UPropertyAnimatorCoreStringHandler::IsPropertySupported(const FPropertyAnimatorCoreData& InPropertyData) const
{
	if (InPropertyData.IsA<FStrProperty>())
	{
		return true;
	}

	return Super::IsPropertySupported(InPropertyData);
}

bool UPropertyAnimatorCoreStringHandler::GetValue(const FPropertyAnimatorCoreData& InPropertyData, FInstancedPropertyBag& OutValue)
{
	const FName PropertyHash(InPropertyData.GetLocatorPathHash());
	OutValue.AddProperty(PropertyHash, EPropertyBagPropertyType::String);

	FString Value;
	InPropertyData.GetPropertyValuePtr(&Value);

	OutValue.SetValueString(PropertyHash, Value);

	return true;
}

bool UPropertyAnimatorCoreStringHandler::SetValue(const FPropertyAnimatorCoreData& InPropertyData, const FInstancedPropertyBag& InValue)
{
	const FName PropertyHash(InPropertyData.GetLocatorPathHash());
	TValueOrError<FString, EPropertyBagResult> ValueResult = InValue.GetValueString(PropertyHash);
	if (!ValueResult.HasValue())
	{
		return false;
	}

	FString& NewValue = ValueResult.GetValue();
	InPropertyData.SetPropertyValuePtr(&NewValue);

	return true;
}

bool UPropertyAnimatorCoreStringHandler::IsAdditiveSupported() const
{
	return true;
}

bool UPropertyAnimatorCoreStringHandler::AddValue(const FPropertyAnimatorCoreData& InPropertyData, const FInstancedPropertyBag& InValue)
{
	const FName PropertyHash(InPropertyData.GetLocatorPathHash());
	const TValueOrError<FString, EPropertyBagResult> ValueResult = InValue.GetValueString(PropertyHash);
	if (!ValueResult.HasValue())
	{
		return false;
	}

	FString Value;
	InPropertyData.GetPropertyValuePtr(&Value);

	// Append
	FString NewValue = Value + ValueResult.GetValue();
	InPropertyData.SetPropertyValuePtr(&NewValue);

	return true;
}

bool UPropertyAnimatorCoreStringHandler::AddValue(const FPropertyAnimatorCoreData& InPropertyData, const FInstancedPropertyBag& InOriginalValue, const FInstancedPropertyBag& InDeltaValue)
{
	const FName PropertyHash(InPropertyData.GetLocatorPathHash());
	const TValueOrError<FString, EPropertyBagResult> OriginalValueResult = InOriginalValue.GetValueString(PropertyHash);
	const TValueOrError<FString, EPropertyBagResult> DeltaValueResult = InDeltaValue.GetValueString(PropertyHash);
	if (!OriginalValueResult.HasValue() || !DeltaValueResult.HasValue())
	{
		return false;
	}

	// Append
	FString NewValue = OriginalValueResult.GetValue() + DeltaValueResult.GetValue();
	InPropertyData.SetPropertyValuePtr(&NewValue);

	return true;
}

bool UPropertyAnimatorCoreStringHandler::SubtractValue(const FPropertyAnimatorCoreData& InPropertyData, const FInstancedPropertyBag& InValue)
{
	const FName PropertyHash(InPropertyData.GetLocatorPathHash());
	const TValueOrError<FString, EPropertyBagResult> ValueResult = InValue.GetValueString(PropertyHash);
	if (!ValueResult.HasValue())
	{
		return false;
	}

	FString Value;
	InPropertyData.GetPropertyValuePtr(&Value);

	// Trim end
	FString NewValue = Value;
	const FString TrimString = ValueResult.GetValue();
	if (NewValue.EndsWith(TrimString))
	{
		NewValue.LeftChopInline(TrimString.Len());
	}

	InPropertyData.SetPropertyValuePtr(&NewValue);

	return true;
}

bool UPropertyAnimatorCoreStringHandler::GetDefaultValue(const FPropertyAnimatorCoreData& InPropertyData, FInstancedPropertyBag& OutValue)
{
	const FName PropertyHash(InPropertyData.GetLocatorPathHash());
	OutValue.AddProperty(PropertyHash, EPropertyBagPropertyType::String);
	OutValue.SetValueString(PropertyHash, FString());
	return true;
}
