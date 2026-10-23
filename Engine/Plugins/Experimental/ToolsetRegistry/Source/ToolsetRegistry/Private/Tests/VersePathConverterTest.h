// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Containers/VersePath.h"

#include "VersePathConverterTest.generated.h"


UCLASS()
class UVersePathConverterTestObject : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(meta = (AICallable), Category = "VersePathConverterTest")
	UE::Core::FVersePath TestVersePathParam(UE::Core::FVersePath TestVersePath) { return TestVersePath; }
};

USTRUCT()
struct FVersePathConverterTest
{
	GENERATED_BODY()
public:
	UPROPERTY()
	UE::Core::FVersePath TestVersePath;
};
