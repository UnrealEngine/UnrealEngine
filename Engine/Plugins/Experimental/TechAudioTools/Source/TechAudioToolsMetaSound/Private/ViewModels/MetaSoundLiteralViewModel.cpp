// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewModels/MetaSoundLiteralViewModel.h"

#include "Viewmodels/TechAudioToolsConversionFunctions.h"
#include "TechAudioToolsFloatMapping.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaSoundLiteralViewModel)

float UMetaSoundLiteralViewModel_Float::GetSourceRangeMin() const
{
	return RangeValues ? RangeValues->GetSourceMin() : 0.f;
}

float UMetaSoundLiteralViewModel_Float::GetSourceRangeMax() const
{
	return RangeValues ? RangeValues->GetSourceMax() : 0.f;
}

ETechAudioToolsFloatUnit UMetaSoundLiteralViewModel_Float::GetSourceUnits() const
{
	return RangeValues ? RangeValues->GetUnits(ETechAudioToolsMappingEndpoint::Source) : ETechAudioToolsFloatUnit::None;
}

float UMetaSoundLiteralViewModel_Float::GetDisplayRangeMin() const
{
	return RangeValues ? RangeValues->GetDisplayMin() : 0.f;
}

float UMetaSoundLiteralViewModel_Float::GetDisplayRangeMax() const
{
	return RangeValues ? RangeValues->GetDisplayMax() : 0.f;
}

ETechAudioToolsFloatUnit UMetaSoundLiteralViewModel_Float::GetDisplayUnits() const
{
	return RangeValues ? RangeValues->GetUnits(ETechAudioToolsMappingEndpoint::Display) : ETechAudioToolsFloatUnit::None;
}

UMetaSoundLiteralViewModel_Float::UMetaSoundLiteralViewModel_Float(const FObjectInitializer& ObjectInitializer)
{
	RangeValues = ObjectInitializer.CreateDefaultSubobject<UTechAudioToolsFloatMapping>(this, TEXT("RangeValues"));
}

void UMetaSoundLiteralViewModel_Float::SetShowDisplayValues(const bool bInIsShowingDisplayValues)
{
	if (!bIsUpdating && RangeValues)
	{
		bIsUpdating = true;
		bShowDisplayValues = bInIsShowingDisplayValues;
		NormalizedValue = bShowDisplayValues ? RangeValues->DisplayToNormalized(DisplayValue) : RangeValues->SourceToNormalized(SourceValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(NormalizedValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(bShowDisplayValues);
		bIsUpdating = false;
	}
}

void UMetaSoundLiteralViewModel_Float::SetLiteral(const FMetasoundFrontendLiteral& InLiteral)
{
	const bool bInitializing = Literal.GetType() == EMetasoundFrontendLiteralType::None;

	if (!bIsUpdating && RangeValues)
	{
		bIsUpdating = true;
		Literal = InLiteral;
		InLiteral.TryGet(SourceValue);
		DisplayValue = RangeValues->SourceToDisplay(SourceValue);
		NormalizedValue = bShowDisplayValues ? RangeValues->DisplayToNormalized(DisplayValue) : RangeValues->SourceToNormalized(SourceValue);

		// Don't broadcast Literal changed when setting the literal for the first time to avoid overriding inherited value
		if (!bInitializing)
		{
			UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Literal);
		}
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(SourceValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(NormalizedValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(DisplayValue);
		bIsUpdating = false;
	}
}

void UMetaSoundLiteralViewModel_Float::SetSourceValue(const float InSourceValue)
{
	if (!bIsUpdating && RangeValues)
	{
		bIsUpdating = true;
		SourceValue = InSourceValue;
		DisplayValue = RangeValues->SourceToDisplay(SourceValue);
		NormalizedValue = bShowDisplayValues ? RangeValues->DisplayToNormalized(DisplayValue) : RangeValues->SourceToNormalized(SourceValue);
		Literal.Set(SourceValue);

		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Literal);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(SourceValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(NormalizedValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(DisplayValue);
		bIsUpdating = false;
	}
}

void UMetaSoundLiteralViewModel_Float::SetNormalizedValue(const float InNormalizedValue)
{
	if (!bIsUpdating && RangeValues)
	{
		bIsUpdating = true;
		NormalizedValue = InNormalizedValue;

		// Properly ensures the normalized range is mapped correctly
		if (bShowDisplayValues)
		{
			DisplayValue = RangeValues->NormalizedToDisplay(InNormalizedValue);
			SourceValue = RangeValues->DisplayToSource(DisplayValue);
		}
		else
		{
			SourceValue = RangeValues->NormalizedToSource(InNormalizedValue);
			DisplayValue = RangeValues->SourceToDisplay(SourceValue);
		}

		Literal.Set(SourceValue);

		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Literal);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(SourceValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(NormalizedValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(DisplayValue);
		bIsUpdating = false;
	}
}

void UMetaSoundLiteralViewModel_Float::SetDisplayValue(const float InDisplayValue)
{
	if (!bIsUpdating && RangeValues)
	{
		bIsUpdating = true;
		DisplayValue = InDisplayValue;
		SourceValue = RangeValues->DisplayToSource(InDisplayValue);
		NormalizedValue = bShowDisplayValues ? RangeValues->DisplayToNormalized(DisplayValue) : RangeValues->SourceToNormalized(SourceValue);
		Literal.Set(SourceValue);

		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(Literal);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(SourceValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(NormalizedValue);
		UE_MVVM_BROADCAST_FIELD_VALUE_CHANGED(DisplayValue);
		bIsUpdating = false;
	}
}
