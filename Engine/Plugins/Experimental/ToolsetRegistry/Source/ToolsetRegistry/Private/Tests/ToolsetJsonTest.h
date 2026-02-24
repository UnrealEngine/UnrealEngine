// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"

#include "ToolsetRegistry/ToolCallAsyncResult.h"

#include "ToolsetJsonTest.generated.h"


UCLASS(BlueprintType)
class UToolsetJsonTestObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintReadWrite, Category="ToolsetTest")
	bool VisibleProperty;

	UPROPERTY()
	bool HiddenProperty;

	UFUNCTION(BlueprintCallable, Category = "Main")
	void TestDefault(
		UObject* TestObject = nullptr, FColor TestColor = FColor(10, 20, 30, 40),
		FLinearColor TestLinearColor = FLinearColor(0.1, 0.2, 0.3, 0.4)) {}
};

USTRUCT(BlueprintType)
struct FToolsetJsonTest
{
	GENERATED_BODY()
public:
	UPROPERTY()
	TObjectPtr<UToolsetJsonTestObject> TestObject;

	UPROPERTY()
	FSoftObjectPath TestObjectPath;

	UPROPERTY()
	TSoftObjectPtr<UToolsetJsonTestObject> TestObjectSoft;

	UPROPERTY()
	TWeakObjectPtr<UToolsetJsonTestObject> TestObjectWeak;

	UPROPERTY()
	TSubclassOf<UToolsetJsonTestObject> TestClass;

	UPROPERTY()
	FSoftClassPath TestClassPath;

	UPROPERTY()
	FColor TestColor = FColor::White;

	UPROPERTY()
	FLinearColor TestLinearColor = FLinearColor::White;

	UPROPERTY()
	TObjectPtr<UToolCallAsyncResult> TestToolCallAsyncResult;
};
