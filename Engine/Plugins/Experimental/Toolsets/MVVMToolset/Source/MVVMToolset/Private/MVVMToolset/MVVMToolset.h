// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MVVMBlueprintView.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "MVVMToolset.generated.h"


USTRUCT(BlueprintType)
struct FMVVMViewModelAssetDescription
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString AssetName;

	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString AssetPath;

	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	TArray<FString> Properties;
};

USTRUCT(BlueprintType)
struct FMVVMViewConversionParameterDescription
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString Value;
};

USTRUCT(BlueprintType)
struct FMVVMViewBindingDescription
{
	GENERATED_BODY()
	
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString BindingId;

	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	EMVVMBindingMode BindingType;


	/* String representation of the binding path, either path or conversion function name */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString SourcePath;
	
	/* String representation of the binding path, either path or conversion function name */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	FString DestinationPath;

	/* Property bindings used as function parameters */
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	TArray<FMVVMViewConversionParameterDescription> SourceConversionParameters;

	/* Is the source path is a conversion function, these are the values for the function parameters*/
	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	TArray<FMVVMViewConversionParameterDescription> DestinationConversionParameters;
};


USTRUCT(BlueprintType)
struct FMVVMViewEventDescription
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	TObjectPtr<UMVVMBlueprintViewEvent> Event;
};

USTRUCT(BlueprintType)
struct FMVVMViewConditionDescription
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MVVM")
	TObjectPtr<UMVVMBlueprintViewCondition> Condition;
};

UCLASS(BlueprintType, Hidden)
class UMVVMToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "MVVM")
	static FString CreateViewModel(const FString& ViewModelName, const FString& PackagePath, const FString& ParentClassName);

	UFUNCTION(BlueprintCallable, Category = "MVVM")
	static void AddViewModelProperty(const FString& ViewModelAssetPath, const FString& PropertyName, const FString& PropertyType, const FString& DefaultValue);

	UFUNCTION(BlueprintCallable, Category = "MVVM")
	static TArray<FMVVMViewModelAssetDescription> ListViewModels(const FString& SearchPath);

	UFUNCTION(BlueprintCallable, Category = "MVVM")
	static TArray<FString> ListViewModelProperties(const FString& ViewModelAssetPath);

	UFUNCTION(BlueprintCallable, Category = "MVVM")
	static TArray<FString> ListWidgetViewModels(const FString& WidgetAssetPath);

	UFUNCTION(BlueprintCallable, Category = "MVVM")
	static TArray<FMVVMViewBindingDescription> ListWidgetViewBindings(const FString& WidgetAssetPath);
	
	UFUNCTION(BlueprintCallable, Category = "MVVM")
	static TArray<FMVVMViewEventDescription> ListWidgetViewEvents(const FString& WidgetAssetPath);

	UFUNCTION(BlueprintCallable, Category = "MVVM")
	static TArray<FMVVMViewConditionDescription> ListWidgetViewConditions(const FString& WidgetAssetPath);
};
