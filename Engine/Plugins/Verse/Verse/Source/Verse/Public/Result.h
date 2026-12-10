// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "VerseInteropUtils.h"
#include "Result.generated.h"

#define UE_API VERSE_API

namespace verse
{

UINTERFACE(Verse = (name = "result", module = "Verse"))
class Uresult : public UInterface
{
	GENERATED_BODY()
};

class Iresult : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (native_callable, decides))
	UE_API virtual TOptional<FVerseValue> GetSuccess();

	UFUNCTION(Verse = (native_callable, decides))
	UE_API virtual TOptional<FVerseValue> GetError();
};

UCLASS(MinimalAPI, Verse = (name = "success_result", module = "Verse"))
class success_result : public UObject VINTERFACES(verse::Iresult)
{
	GENERATED_BODY()

private:
	UPROPERTY()
	TVal<FVerseValue> Success{ FVerseValue::EConstruct::UninitializedValue };

public:
	UE_API static TNonNullPtr<success_result> New(FVerseValue Success);
};

UCLASS(MinimalAPI, Verse = (name = "error_result", module = "Verse"))
class error_result : public UObject VINTERFACES(verse::Iresult)
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TVal<FVerseValue> Error{ FVerseValue::EConstruct::UninitializedValue };

public:
	UE_API static TNonNullPtr<error_result> New(FVerseValue Error);
};
}

#undef UE_API