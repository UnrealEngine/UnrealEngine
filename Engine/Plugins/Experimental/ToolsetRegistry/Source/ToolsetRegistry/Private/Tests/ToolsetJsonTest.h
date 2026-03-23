// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/KismetSystemLibrary.h"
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

	// No CPF_Edit/BlueprintVisible/BlueprintAssignable → AccessProtected for both get and set.
	UPROPERTY()
	bool HiddenProperty;

	// CPF_Edit | CPF_EditConst → accessible for get, ReadOnly for set.
	UPROPERTY(VisibleAnywhere, Category="ToolsetTest")
	bool ReadOnlyProperty;

	// CPF_Edit | CPF_DisableEditOnInstance → accessible for get, CannotEditInstance on non-templates.
	UPROPERTY(EditDefaultsOnly, Category="ToolsetTest")
	bool DefaultsOnlyProperty;

	// CPF_Edit | CPF_DisableEditOnTemplate → accessible for get, CannotEditTemplate on templates (CDOs).
	UPROPERTY(EditInstanceOnly, Category="ToolsetTest")
	bool InstanceOnlyProperty;

	UFUNCTION(BlueprintCallable, Category = "Main")
	void TestDefault(
		UObject* TestObject = nullptr, FColor TestColor = FColor(10, 20, 30, 40),
		FLinearColor TestLinearColor = FLinearColor(0.1, 0.2, 0.3, 0.4)) {}

	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestOptionalObject(
		UObject* TestObject = nullptr) {}

	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestObjectParam(
		UObject* TestObject) {}

	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestSpecObjectParam(
		UToolsetJsonTestObject* TestObject) {}

	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestClassParam(
		UClass* TestClass) {}

	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestSubClassParam(
		TSubclassOf<UToolsetJsonTestObject> TestClass) {}

	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestSoftObjectParam(
		TSoftObjectPtr<UToolsetJsonTestObject> TestObject) {}

	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestSoftClassParam(
		TSoftClassPtr<UToolsetJsonTestObject> TestClass) {}

	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestSoftClassPathParam(
		FSoftClassPath TestClassPath) {}

	// Functions for testing FToolCallScriptExceptionHandler
	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestMultipleRefs(
		UToolsetJsonTestObject* FirstObject,
		UToolsetJsonTestObject* SecondObject) {}

	UFUNCTION(BlueprintCallable, Category = "ToolsetTest")
	void TestEmptyError()
	{
		// Raise an explicitly empty error
		UKismetSystemLibrary::RaiseScriptError(FString());
	}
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
	FTransform TestTransform;

	UPROPERTY()
	TObjectPtr<UToolCallAsyncResult> TestToolCallAsyncResult;
};
