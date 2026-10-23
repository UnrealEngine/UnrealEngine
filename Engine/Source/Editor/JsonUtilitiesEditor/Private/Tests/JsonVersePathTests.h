// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/VersePath.h"

#include "JsonVersePathTests.generated.h"

USTRUCT()
struct FJsonVersePathTestStruct
{
	GENERATED_BODY()

	UPROPERTY()
	UE::Core::FVersePath Path;

	UPROPERTY()
	TArray<UE::Core::FVersePath> Paths;
};
