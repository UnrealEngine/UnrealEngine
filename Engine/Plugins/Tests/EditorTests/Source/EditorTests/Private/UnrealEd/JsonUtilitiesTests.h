// Copyright Epic Games, Inc. All Rights Reserved. 


#pragma once


#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"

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
 * FFunctionParamStruct
 * Used for testing how structs end up working with function parameters in function schemas.
 */
USTRUCT(BlueprintType)
struct FFunctionParamStruct
{
	GENERATED_BODY()
	
	UPROPERTY(Category="Main", BlueprintReadWrite, EditAnywhere)
	FString AString = "";

	UPROPERTY(Category="Main", BlueprintReadWrite, EditAnywhere)
	FString BString = "";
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
	 * @return TestFuncReturnValueDesc
	 */
	UFUNCTION(BlueprintCallable, Category="Main") 
	float TestFunc(const FJsonUtilitiesFakeStruct TestFuncParamFakeStruct, const bool bTestFuncParamBool = true, 
		const float TestFuncParamFloat = 1.23f, const int32 TestFuncParamInt = 123,
		const EJsonUtilitiesFakeEnum TestFuncParamEnum = EJsonUtilitiesFakeEnum::One)
	{
		// This function is for testing schema generation for a function with 
		// simpler parameters.
		
		return 0.0f;
	}
	
	/**
	 * TestEngineStructFuncDesc
	 * @param SoftObjectPath TestEngineStructFuncParamSoftObjectPathDesc 
	 * @param SoftClassPath TestEngineStructFuncParamSoftClassPathDesc 
	 * @param FunctionParamStruct TestEngineStructFuncParamFunctionParamStructDesc 
	 * @param LinearColor TestEngineStructFuncParamLinearColorDesc 
	 * @param Color TestEngineStructFuncParamColorDesc 
	 * @param Quat TestEngineStructFuncParamQuatDesc 
	 * @param Rotator TestEngineStructFuncParamRotatorDesc 
	 * @param Transform TestEngineStructFuncParamTransformDesc 
	 * @param Vector TestEngineStructFuncParamVectorDesc
	 * @return TestEngineStructFuncReturnValueDesc
	 */
	UFUNCTION(BlueprintCallable, Category="Main", meta=(
		CPP_Default_SoftObjectPath="/Game/MyFolder/MyAsset.MyAsset", 
		CPP_Default_SoftClassPath="/Game/MyFolder/MyActorBP.MyMyActorBP_C",
		CPP_Default_FunctionParamStruct="(AString=\"AAA\",BString=\"BBB\")",
		CPP_Default_LinearColor="(R=0.1,G=0.2,B=0.3,A=0.4)",
		CPP_Default_Color="(R=10,G=20,B=30,A=40)",
		CPP_Default_Quat="(X=0.1,Y=0.2,Z=0.3,W=0.4)",
		CPP_Default_Rotator="(Roll=30,Yaw=10,Pitch=20)",
		CPP_Default_Transform="(Rotation=(X=0.1,Y=0.2,Z=0.3,W=0.4),Translation=(X=1,Y=2,Z=3),Scale3D=(X=10,Y=20,Z=30))"))
	float TestEngineStructFunc(
		FSoftObjectPath SoftObjectPath, 
		FSoftClassPath SoftClassPath,
		FFunctionParamStruct FunctionParamStruct, 
		FLinearColor LinearColor, FColor Color,
		FQuat Quat, FRotator Rotator, FTransform Transform, 
		FVector Vector = FVector::UpVector)
	{
		// This function is for testing schema generation for a function with
		// more complex struct parameters, with defaults.
		// UHT does allow some structs of be initialized in the declaration, like FVector.
		// UHT does not allow most other structs to be initialized in the declaration, like 
		// FSoftObjectPath, or arbitrary structs like FFunctionParamStruct.. and for those we 
		// need to use CPP_Default_XXX. 
		// The real purpose of this function is for testing how these defaults end up looking in
		// the generated JSON schema.

		return 0.0f;
	}
	
	/**
	 * TestIllegalFuncDesc
	 * @return TestIllegalFuncReturnValueDesc
	 */
	UFUNCTION(BlueprintCallable, Category="Main")
	UObject* TestIllegalFunc(
		int32 IntParamA = 1, 
		UObject* ObjectParam = nullptr, 
		int32 IntParamB = 2, 
		UClass* ClassParam = nullptr, 
		int32 IntParamC = 3)
	{
		// This function is for testing schema generation for a function with some parameters that 
		// can't be represented in the JSON schema.

		return nullptr;
	}
};

