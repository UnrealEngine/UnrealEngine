// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "VerseEditorOpenResult.generated.h"

/** What happened to the most recent ISolarisEditorModule::EditVerseFile call. For scripting and tests. */
USTRUCT(BlueprintType)
struct SOLARISEDITOR_API FVerseEditorOpenResult
{
	GENERATED_BODY()

	/** The Verse editor that opened the file; None if the request was rejected or only the OS fallback opened it. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Editor")
	FName EditorId;

	UPROPERTY(BlueprintReadOnly, Category = "Verse Editor")
	FString FilePath;

	UPROPERTY(BlueprintReadOnly, Category = "Verse Editor")
	int32 Line = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Verse Editor")
	int32 Column = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Verse Editor")
	bool bSucceeded = false;

	/** True if no Verse editor could open the file and it was handed to the OS default application. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Editor")
	bool bUsedOsFallback = false;
};
