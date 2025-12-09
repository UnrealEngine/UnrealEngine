// Copyright Epic Games, Inc. All Rights Reserved. 


#pragma once


#include "CoreMinimal.h"

#include "JsonUtilitiesTests.generated.h"


static const FString ExpectedTestFloatDescription = FString(TEXT("TestFloatDesc"));
static constexpr float ExpectedTestFloatMinimum = -101.0f;
static constexpr float ExpectedTestFloatMaximum = 102.0f;

static const FString ExpectedTestIntDescription = FString(TEXT("TestIntDesc"));
static constexpr int32 ExpectedTestIntMinimum = -201;
static constexpr int32 ExpectedTestIntMaximum = 202;

static const FString ExpectedTestBoolDescription = FString(TEXT("TestBoolDesc"));

static const FString ExpectedTestEnumDescription = FString(TEXT("TestEnumDesc"));
static const TArray<FString> ExpectedTestEnumValues = {TEXT("Zero"), TEXT("One")};

static const FString ExpectedTestStringDescription = FString(TEXT("TestStringDesc"));

static const FString ExpectedTestNestedStructADescription = FString(TEXT("TestNestedStructADesc"));
static const FString ExpectedTestNestedStructBDescription = FString(TEXT("TestNestedStructBDesc"));
static const FString ExpectedTestNestedStructCDescription = FString(TEXT("TestNestedStructCDesc"));
static const FString ExpectedTestNestedStructDDescription = FString(TEXT("TestNestedStructDDesc"));

static const FString ExpectedTestFuncDescription = FString(TEXT("TestFuncDesc"));
static const FString ExpectedTestFuncWorldContext = FString(TEXT("TestFuncParamWorldContextObject"));
static const FString ExpectedTestFuncParamFloatDescription = FString(TEXT("TestFuncParamFloatDesc"));
static const FString ExpectedTestFuncParamWorldContextObjectDescription = FString(TEXT("TestFuncParamWorldContextObjectDesc"));
static const FString ExpectedTestFuncReturnValueDescription = FString(TEXT("TestFuncReturnValueDesc"));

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
	float TestNestedStructAFloat = 0.0f;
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
	float TestNestedStructBFloat = 0.0f;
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
	float TestNestedStructCFloat = 0.0f;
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
	float TestFloat = 0.0f;
	
	/**
	 * TestIntDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main", meta=(ClampMin="-201", ClampMax="202"))
	int32 TestInt = 0;

	/**
	 * TestBoolDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main")
	bool TestBool = false;

	/**
	 * TestStringDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main")
	FString TestString = "";
	
	/**
	 * TestEnumDesc
	 */ 
	UPROPERTY(EditAnywhere, Category="Main")
	EJsonUtilitiesFakeEnum TestEnum = EJsonUtilitiesFakeEnum::Zero;
	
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
	 * @param TestFuncParamWorldContextObject TestFuncParamWorldContextObjectDesc
	 * @param TestFuncParamFloat TestFuncParamFloatDesc
	 * @return TestFuncReturnValueDesc
	 */
	UFUNCTION(BlueprintCallable, Category="Main", meta=(WorldContext="TestFuncParamWorldContextObject")) 
	float TestFunc(const float TestFuncParamFloat, const FJsonUtilitiesFakeStruct FakeStruct, const UObject* TestFuncParamWorldContextObject = nullptr)
	{
		return 0.0f;
	}
};

