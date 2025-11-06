// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVDataAttributeValue.h"

#include "GeometryCollection/ManagedArrayCollection.h"

FPVAttributeScalarValue::FPVAttributeScalarValue(const FName InGroupName, const FName InAttributeName, EManagedArrayType InAttributeType,
                                                               const FManagedArrayCollection& InCollection)
	: FPVAttributeValueInterface(InGroupName, InAttributeName, InAttributeType, InCollection)
{
	if (InCollection.HasAttribute(InAttributeName, InGroupName))
	{
		if (InAttributeType == EManagedArrayType::FInt32Type)
		{
			const TManagedArray<int>& FloatAttributesArray = InCollection.GetAttribute<int>(InAttributeName, InGroupName);

			for (int i = 0; i < FloatAttributesArray.Num(); i++)
			{
				ValueArray.Add(FloatAttributesArray[i]);
			}
		}
		else if (InAttributeType == EManagedArrayType::FFloatType)
		{
			const TManagedArray<float>& FloatAttributesArray = InCollection.GetAttribute<float>(InAttributeName, InGroupName);

			for (int i = 0; i < FloatAttributesArray.Num(); i++)
			{
				ValueArray.Add(FloatAttributesArray[i]);
			}	
		}
		else
		{
			check(false);
		}
	}
}

TArray<FText> FPVAttributeScalarValue::ToText()
{
	TArray<FText> TextArray;
	
	for (int i = 0; i < ValueArray.Num(); i++)
	{
		TextArray.Add(FText::AsNumber(ValueArray[i]));
	}

	return TextArray;
}

TArray<FVector> FPVAttributeScalarValue::ToVectors()
{
	return TArray<FVector>();
}

TArray<TArray<FVector>> FPVAttributeScalarValue::ToVectorArrays()
{
	return TArray<TArray<FVector>>();
}

FPVAttributeVectorValue::FPVAttributeVectorValue(const FName InGroupName, const FName InAttributeName,
                                                               EManagedArrayType InAttributeType, const FManagedArrayCollection& InCollection)
: FPVAttributeValueInterface(InGroupName, InAttributeName, InAttributeType, InCollection)
{
	if (InCollection.HasAttribute(InAttributeName, InGroupName))
	{
		if (InAttributeType == EManagedArrayType::FVectorType)
		{
			const TManagedArray<FVector3f>& VectorAttributesArray = InCollection.GetAttribute<FVector3f>(InAttributeName, InGroupName);

			for (int i = 0; i < VectorAttributesArray.Num(); i++)
			{
				ValueArray.Add(FVector(VectorAttributesArray[i].X, VectorAttributesArray[i].Y, VectorAttributesArray[i].Z));
			}
		}
		else
		{
			check(false);
		}
	}
}

TArray<FText> FPVAttributeVectorValue::ToText()
{
	TArray<FText> TextArray;
	
	for (int i = 0; i < ValueArray.Num(); i++)
	{
		TextArray.Add(ValueArray[i].ToText());
	}

	return TextArray;
}

TArray<FVector> FPVAttributeVectorValue::ToVectors()
{
	return ValueArray;
}

TArray<TArray<FVector>> FPVAttributeVectorValue::ToVectorArrays()
{
	TArray<TArray<FVector>> VectorArrays;
	VectorArrays.SetNum(ValueArray.Num());

	for (int i = 0; i < ValueArray.Num(); i++)
	{
		VectorArrays[i] = { ValueArray[i] };
	}

	return VectorArrays;
}

FPVAttributeVectorArrayValue::FPVAttributeVectorArrayValue(const FName InGroupName, const FName InAttributeName,
	EManagedArrayType InAttributeType, const FManagedArrayCollection& InCollection)
	: FPVAttributeValueInterface(InGroupName, InAttributeName, InAttributeType, InCollection)
{
	if (InCollection.HasAttribute(InAttributeName, InGroupName))
	{
		check(InAttributeType == EManagedArrayType::FFVectorArrayType);

		const TManagedArray<TArray<FVector3f>>& VectorArrayAttributesArray = InCollection.GetAttribute<TArray<FVector3f>>(InAttributeName, InGroupName);

		for (int32 i = 0; i < VectorArrayAttributesArray.Num(); i++)
		{
			const TArray<FVector3f> VectorArray = VectorArrayAttributesArray[i];
			TArray<FVector>& Value = ValueArray.AddDefaulted_GetRef();
			Value.SetNumUninitialized(VectorArray.Num());
			for (int32 j = 0; j < VectorArray.Num(); ++j)
			{
				Value[j] = FVector(VectorArray[j].X, VectorArray[j].Y, VectorArray[j].Z);
			}
		}
	}
}

TArray<FText> FPVAttributeVectorArrayValue::ToText()
{
	TArray<FText> TextArray;

	for (const TArray<FVector>& Value : ValueArray)
	{
		FString OutTextString = TEXT("{ ");
		for (int32 i = 0; i < Value.Num(); ++i)
		{
			OutTextString += FString::Printf(TEXT("{ %s }"), *Value[i].ToString());
			if (i != Value.Num() - 1)
			{
				OutTextString += ", ";
			}
		}
		OutTextString += " }";
		
		TextArray.Add(FText::FromString(OutTextString));
	}

	return TextArray;
}

TArray<FVector> FPVAttributeVectorArrayValue::ToVectors()
{
	TArray<FVector> Vectors;

	for (const TArray<FVector>& Value : ValueArray)
	{
		for (const FVector& Vector : Value)
		{
			Vectors.Add(Vector);
		}
	}

	return Vectors;
}

TArray<TArray<FVector>> FPVAttributeVectorArrayValue::ToVectorArrays()
{
	return ValueArray;
}