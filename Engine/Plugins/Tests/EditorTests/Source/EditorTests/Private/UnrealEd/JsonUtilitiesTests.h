// Copyright Epic Games, Inc. All Rights Reserved. 


#pragma once


#include "CoreMinimal.h"

#include "JsonUtilitiesTests.generated.h"


// NOTE_JSON_UTILITIES_EDITOR_TEST_BLUEPRINT_DEFAULTS
// Default values for function parameters in the metadata will only be available if a class is
// BlueprintType and a function is a Blueprint function.

UENUM()
enum class EJsonUtilitiesFakeEnum : uint8
{
	Zero = 0,
	One = 1
};

/**
 * TestNestedStructADesc
 */
USTRUCT() 
struct FJsonUtilitiesFakeNestedStructA
{
	GENERATED_BODY()
	
	/**
	 * TestNestedFloatDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Nested", meta=(ClampMin="-301", ClampMax="302"))
	float TestNestedStructAFloat = 3.0f;
};

/**
 * TestNestedStructBDesc
 */
USTRUCT() 
struct FJsonUtilitiesFakeNestedStructB
{
	GENERATED_BODY()
	
	/**
	 * TestNestedFloatDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Nested", meta=(ClampMin="-401", ClampMax="402"))
	float TestNestedStructBFloat = 4.0f;
};

/**
 * TestNestedStructCDesc
 */
USTRUCT() 
struct FJsonUtilitiesFakeNestedStructC
{
	GENERATED_BODY()
	
	/**
	 * TestNestedFloatDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Nested", meta=(ClampMin="-501", ClampMax="502"))
	float TestNestedStructCFloat = 5.0f;
};

/**
 * TestNestedStructDDesc
 */
USTRUCT() 
struct FJsonUtilitiesFakeNestedStructD
{
	GENERATED_BODY()
	
	/**
	 * TestNestedStructBDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Nested")
	FJsonUtilitiesFakeNestedStructB TestNestedStructB;
	
	/**
	 * TestNestedStructCDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Nested")
	FJsonUtilitiesFakeNestedStructC TestNestedStructC;
};

/**
 * TestStructDesc
 */
USTRUCT(BlueprintType)
struct FJsonUtilitiesFakeStruct
{
	GENERATED_BODY()
	
	/**
	 * TestFloatDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main", meta=(ClampMin="-101.0", ClampMax="102.0"))
	float TestFloat = 1.0f;
	
	/**
	 * TestIntDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main", meta=(ClampMin="-201", ClampMax="202"))
	int32 TestInt = 2;

	/**
	 * TestBoolDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main")
	bool TestBool = true;

	/**
	 * TestStringDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main")
	FString TestString = "DefaultString";
	
	/**
	 * TestEnumDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main")
	EJsonUtilitiesFakeEnum TestEnum = EJsonUtilitiesFakeEnum::One;
	
	/**
	 * TestNestedStructDDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main")
	FJsonUtilitiesFakeNestedStructD TestNestedStructD;
	
	/**
	 * TestNestedStructADesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main")
	FJsonUtilitiesFakeNestedStructA TestNestedStructA;
};

/**
 * TestClassDesc
 */
UCLASS(BlueprintType)
class UJsonUtilitiesFakeClass : public UObject, public FJsonUtilitiesFakeStruct
{
	GENERATED_BODY()
	
	/**
	 * TestFuncDesc
	 * @param TestFuncParamFakeStruct TestFuncParamFakeStructDesc
	 * @param bTestFuncParamBool TestFuncParamBoolDesc
	 * @param TestFuncParamFloat TestFuncParamFloatDesc
	 * @param TestFuncParamInt TestFuncParamIntDesc
	 * @param TestFuncParamEnum TestFuncParamEnumDesc
	 * @param TestFuncParamWorldContextObject TestFuncParamWorldContextObjectDesc
	 * @return TestFuncReturnValueDesc
	 */
	UFUNCTION(BlueprintCallable, Category="Main", meta=(WorldContext="TestFuncParamWorldContextObject")) 
	float TestFunc(const FJsonUtilitiesFakeStruct TestFuncParamFakeStruct, const bool bTestFuncParamBool = true, 
		const float TestFuncParamFloat = 1.23f, const int32 TestFuncParamInt = 123,
		const EJsonUtilitiesFakeEnum TestFuncParamEnum = EJsonUtilitiesFakeEnum::One, const UObject* TestFuncParamWorldContextObject = nullptr)
	{
		return 0.0f;
	}
};

