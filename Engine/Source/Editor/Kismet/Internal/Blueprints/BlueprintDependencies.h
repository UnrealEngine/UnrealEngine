// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cooker/CookDependency.h"

#include "BlueprintDependencies.generated.h"

USTRUCT()
struct FInheritanceDependency
{
	GENERATED_BODY()
	
	UPROPERTY()
	FName PackageName;

	UPROPERTY()
	FName NativeClassName;

	UPROPERTY()
	FString Hash;
};

USTRUCT()
struct FBlueprintDependencies
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FInheritanceDependency> InheritanceChain;
};

namespace UE::Private::BlueprintDependencies
{
KISMET_API UE::Cook::FCookDependency RecordCookDependencies(const UBlueprint* BP);
}
