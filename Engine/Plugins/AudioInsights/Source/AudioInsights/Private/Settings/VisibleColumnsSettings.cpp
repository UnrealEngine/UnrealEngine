// Copyright Epic Games, Inc. All Rights Reserved.
#include "Settings/VisibleColumnsSettings.h"

bool FVisibleColumnsSettings::GetIsVisible(const FName& ColumnId) const
{
	const FName PropertyName(TEXT("b") + ColumnId.ToString());
	if (const FProperty* Property = FindProperty(PropertyName))
	{
		if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
		{
			return BoolProperty->GetPropertyValue_InContainer(this);
		}
	}

	ensureMsgf(false, TEXT("No VisibleColumns setting for ColumnId: %s"), *ColumnId.ToString());
	return false;
}

void FVisibleColumnsSettings::SetIsVisible(const FName& ColumnId, const bool bIsVisible)
{
	const FName PropertyName(TEXT("b") + ColumnId.ToString());
	if (const FProperty* Property = FindProperty(PropertyName))
	{
		if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
		{
			BoolProperty->SetPropertyValue_InContainer(this, bIsVisible);
		}
	}
}