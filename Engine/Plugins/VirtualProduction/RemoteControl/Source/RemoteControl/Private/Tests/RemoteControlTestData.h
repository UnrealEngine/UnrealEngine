// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"

#include "RemoteControlTestData.generated.h"

USTRUCT(BlueprintType)
struct FRemoteControlTestStruct
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "RC")
	bool bSomeBool = true;
	
	UPROPERTY(EditAnywhere, Category = "RC")
	uint32 SomeUInt32 = 45;

	UPROPERTY(EditAnywhere, Category = "RC")
	float SomeFloat = 49.0f;

	UPROPERTY(EditAnywhere, Category = "RC")
	FVector SomeVector = {0.2f, 0.3f, 0.6f};

	UPROPERTY(EditAnywhere, Category = "RC")
	FRotator SomeRotator = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, Category = "RC", meta = (ClampMin = 20, ClampMax = 145))
	int32 SomeClampedInt = 5;

	UPROPERTY(EditAnywhere, Category = "RC", meta = (ClampMin = 0.2f, ClampMax = 0.92f))
	float SomeClampedFloat = 0.25f;
};

USTRUCT()
struct FRemoteControlTestInnerStruct
{
	GENERATED_BODY()

	FRemoteControlTestInnerStruct()
	{
		FloatArray.Add(10.0f);
		FloatArray.Add(104.01f);
		FloatArray.Add(-9.04f);

		// VectorArray.Add({0.5f, 0.6f, 15.05f});
		// VectorArray.Add({-45.5f, 55.0f, 98.1f});
		ArrayOfVectors.Add({1.0f, 1.0f, 1.0f});
	}

	FRemoteControlTestInnerStruct(uint8 Index)
		: Color(FColor(Index, Index, Index, Index))
	{
	}

	UPROPERTY()
	FColor Color = FColor(1,2,3,4 );

	UPROPERTY()
	TArray<float> FloatArray;

	UPROPERTY()
	TArray<FVector> ArrayOfVectors;
};

UCLASS()
class URemoteControlTestObject : public UObject
{
public:
	GENERATED_BODY()

	URemoteControlTestObject()
	{
		for (int8 i = 0; i < 3; i++)
		{
			CStyleIntArray[i] = i+1;
			IntArray.Add(i+1);
			FloatArray.Add((float)i+1);
			IntSet.Add(i+1);
			IntMap.Add(i, i+1);
			IntInnerStructMap.Add((int32)i, FRemoteControlTestInnerStruct((uint8)i));
		}

		StringColorMap.Add(TEXT("mykey"), FColor{1,2,3,4});
	}

	UPROPERTY()
	int32 CStyleIntArray[3];

	UPROPERTY()
	TArray<int32> IntArray;

	UPROPERTY()
	TArray<float> FloatArray;

	UPROPERTY()
	TSet<int32> IntSet;

	UPROPERTY()
	TMap<int32, int32> IntMap;

	UPROPERTY()
	TMap<int32, FRemoteControlTestInnerStruct> IntInnerStructMap;

	UPROPERTY()
	TMap<FString, FColor> StringColorMap;
};

/**
 * Properties are EditDefaultsOnly so instance access is only granted through a setter,
 * and have a native Getter so read access doesn't mask the write access result.
 */
UCLASS()
class URemoteControlSetterTestObject : public UObject
{
public:
	GENERATED_BODY()

	int32 GetMetadataOnlySetterValue() const { return MetadataOnlySetterValue; }

	int32 GetMetadataAndConventionSetterValue() const { return MetadataAndConventionSetterValue; }

	int32 GetConventionSetterValue() const { return ConventionSetterValue; }

	/** Only reachable through the BlueprintSetter metadata, which doesn't exist in packaged builds. */
	UFUNCTION(BlueprintSetter)
	void ApplyMetadataOnlySetterValue(int32 NewValue) { MetadataOnlySetterValue = NewValue; }

	UFUNCTION(BlueprintSetter)
	void ApplyMetadataAndConventionSetterValue(int32 NewValue) { MetadataAndConventionSetterValue = NewValue; }

	/** Found by name in packaged builds, where ApplyMetadataAndConventionSetterValue is not. */
	UFUNCTION()
	void SetMetadataAndConventionSetterValue(int32 NewValue) { MetadataAndConventionSetterValue = NewValue; }

	UFUNCTION()
	void SetConventionSetterValue(int32 NewValue) { ConventionSetterValue = NewValue; }

	UPROPERTY(EditDefaultsOnly, Getter, BlueprintSetter = ApplyMetadataOnlySetterValue, Category = "RC")
	int32 MetadataOnlySetterValue = 0;

	UPROPERTY(EditDefaultsOnly, Getter, BlueprintSetter = ApplyMetadataAndConventionSetterValue, Category = "RC")
	int32 MetadataAndConventionSetterValue = 0;

	UPROPERTY(EditDefaultsOnly, Getter, Category = "RC")
	int32 ConventionSetterValue = 0;
};
