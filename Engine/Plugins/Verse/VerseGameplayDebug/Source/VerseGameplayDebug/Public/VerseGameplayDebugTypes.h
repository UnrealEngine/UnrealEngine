// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
//#include "UObject/ObjectMacros.h"

#include "VerseGameplayDebugTypes.generated.h"

// Temporary struct used to carry cheat messages between valkyrie editor and server side script
USTRUCT()
struct FVerseGameplayStringDebugMessage
{
	GENERATED_BODY()

	FVerseGameplayStringDebugMessage() { }

	FVerseGameplayStringDebugMessage(FName InName, const FString& InString)
		: Name(InName)
		, String(InString)
	{ }

	UPROPERTY()
	FName Name;

	UPROPERTY()
	FString String;
};