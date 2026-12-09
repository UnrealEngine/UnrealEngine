// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Containers/VersePath.h"

#include "VersePathJsonTest.generated.h"


UCLASS()
class UVersePathJsonTestObject : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(meta = (AICallable), Category = "VersePathJsonTest")
	UE::Core::FVersePath TestVersePathParam(UE::Core::FVersePath TestVersePath) { return TestVersePath; }
};

USTRUCT()
struct FVersePathJsonTest
{
	GENERATED_BODY()
public:
	UPROPERTY()
	UE::Core::FVersePath TestVersePath;
};
