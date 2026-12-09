// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BindableValue/UAFBindableTypes.h"
#include "GameFramework/Actor.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/Object.h"

#include "UAFBindableResetTestTypes.generated.h"

// A struct that declares a bindable with one default.
USTRUCT()
struct FUAFBindableResetTestBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	FBindableFloat Alpha = 1.0f;
};

// A struct whose constructor gives the inherited bindable another default.
USTRUCT()
struct FUAFBindableResetTestDerived : public FUAFBindableResetTestBase
{
	GENERATED_BODY()

	FUAFBindableResetTestDerived()
	{
		Alpha = 0.5f;
	}
};

// A struct that declares an array of bindables, whose elements have no declared default.
USTRUCT()
struct FUAFBindableResetTestArrays
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	TArray<FBindableFloat> Values;
};

// Struct and object bindables whose type the declaring struct gives.
USTRUCT()
struct FUAFBindableResetTestTyped
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	FBindableStruct Location = FBindableStruct(FVector(1.0, 2.0, 3.0));

	UPROPERTY(EditAnywhere, Category = "Test")
	FBindableObject Target = FBindableObject(AActor::StaticClass());
};

// Bindables that a class declares, for Reset to Default against the archetype, and the rows that keep the engine reset.
UCLASS()
class UUAFBindableResetTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	FBindableFloat Weight = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Test")
	FBindableFloat Fixed[2] = { 1.0f, 2.0f };

	UPROPERTY(VisibleAnywhere, Category = "Test")
	FBindableFloat ReadOnly = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Test", meta = (NoResetToDefault))
	FBindableFloat NoReset = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Test")
	TArray<FBindableFloat> Weights;

	UPROPERTY(EditAnywhere, Category = "Test")
	FUAFBindableResetTestArrays Arrays;

	UPROPERTY(EditAnywhere, Category = "Test")
	FInstancedPropertyBag Bag;
};

// Bindables whose default the declaring struct alone does not give.
UCLASS()
class UUAFBindableResetTestStructsObject : public UObject
{
	GENERATED_BODY()

public:
	// Untyped in C++, so the details panel gives it the type of the meta tag.
	UPROPERTY(EditAnywhere, Category = "Test", meta = (BindableStructType = "/Script/Engine.TransformTrajectory"))
	FBindableStruct TaggedStruct;

	// Untyped in C++, so the details panel gives it the class of the meta tag.
	UPROPERTY(EditAnywhere, Category = "Test", meta = (BindableObjectType = "/Script/Engine.Actor"))
	FBindableObject TaggedObject;

	UPROPERTY(EditAnywhere, Category = "Test")
	FUAFBindableResetTestDerived Derived;

	UPROPERTY(EditAnywhere, Category = "Test")
	TInstancedStruct<FUAFBindableResetTestBase> InstancedDerived = TInstancedStruct<FUAFBindableResetTestBase>::Make<FUAFBindableResetTestDerived>();

	UPROPERTY(EditAnywhere, Category = "Test")
	FUAFBindableResetTestTyped Typed;

	// Untyped in C++ and without a meta tag, so only a binding or its owner gives it a type.
	UPROPERTY(EditAnywhere, Category = "Test")
	FBindableStruct UntypedStruct;

	// Untyped in C++ and without a meta tag, so only a binding or its owner gives it a class.
	UPROPERTY(EditAnywhere, Category = "Test")
	FBindableObject UntypedObject;

	// Untyped in C++, so only a binding gives it a type.
	UPROPERTY(EditAnywhere, Category = "Test", meta = (RequireBinding))
	FBindableStruct RequiredStruct;
};
