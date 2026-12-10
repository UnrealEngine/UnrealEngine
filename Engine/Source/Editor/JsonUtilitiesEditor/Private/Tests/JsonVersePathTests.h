// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/VersePath.h"
#include "UObject/Object.h"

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

UCLASS()
class UJsonVersePathTestClass : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(meta = (CPP_Default_EmptyDefaultPath = "", CPP_Default_DefaultPath = "/username@domain.com/MyModule"))
	//~ @note UHT cannot parse a Verse path default, so the CPP_Default metadata gives the defaults.
	void TestFunc(const UE::Core::FVersePath& RequiredPath, const UE::Core::FVersePath& EmptyDefaultPath, const UE::Core::FVersePath& DefaultPath)
	{
	}
};
