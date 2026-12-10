// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "Templates/NonNullPointer.h"
#include "VerseString.h"
#include "VerseDiagnostic.generated.h"

#define UE_API VERSE_API

namespace verse
{
class diagnostic;

UINTERFACE(Verse = (name = "diagnosable", module = "Verse"))
class Udiagnosable : public UInterface
{
	GENERATED_BODY()
};

class Idiagnosable : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (native_callable))
	UE_API virtual TNonNullPtr<verse::diagnostic> GetDiagnostic();
};
	
UCLASS(MinimalAPI, Verse = (name = "diagnostic", module = "Verse"))
class diagnostic : public UObject VINTERFACES(verse::Idiagnosable)
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TVal<verse::string> String;

	static UE_API TNonNullPtr<diagnostic> New(string&& String);
};
}

#undef UE_API
