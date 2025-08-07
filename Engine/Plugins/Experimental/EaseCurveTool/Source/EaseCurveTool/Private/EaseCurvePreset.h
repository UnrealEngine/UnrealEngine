// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "EaseCurveTangents.h"
#include "Templates/SharedPointer.h"
#include "EaseCurvePreset.generated.h"

USTRUCT()
struct FEaseCurvePreset
{
	GENERATED_BODY()

	FEaseCurvePreset() {}
	FEaseCurvePreset(const FText& InName, const FText& InCategory, const FEaseCurveTangents& InTangents)
		: Name(InName), Category(InCategory), Tangents(InTangents)
	{}

	FORCEINLINE bool operator==(const FEaseCurvePreset& InRhs) const
	{
		return Name.EqualToCaseIgnored(InRhs.Name)
			&& Category.EqualToCaseIgnored(InRhs.Category);
	}
	FORCEINLINE bool operator!=(const FEaseCurvePreset& InRhs) const
	{
		return !(*this == InRhs);
	}
	FORCEINLINE bool operator<(const FEaseCurvePreset& InRhs) const
	{
		// Order from soft to hard based on curve length
		return Category.CompareToCaseIgnored(InRhs.Category) < 0
			&& Name.CompareToCaseIgnored(InRhs.Name) < 0
			&& Tangents.CalculateCurveLength() < InRhs.Tangents.CalculateCurveLength();
	}

	UPROPERTY(Config, EditAnywhere, Category = "EaseCurvePreset")
	FText Name;

	UPROPERTY(Config, EditAnywhere, Category = "EaseCurvePreset")
	FText Category;

	UPROPERTY(Config, EditAnywhere, Category = "EaseCurvePreset")
	FEaseCurveTangents Tangents;
};
