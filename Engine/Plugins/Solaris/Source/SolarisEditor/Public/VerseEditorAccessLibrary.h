// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "VerseEditorOpenResult.h"
#include "VerseEditorAccessLibrary.generated.h"

#define UE_API SOLARISEDITOR_API

/**
 * Scripting access to the Verse editor choice (Editor Preferences > Content Editors > Verse > Verse Editor).
 * Python: unreal.VerseEditorAccess
 */
UCLASS(MinimalAPI, meta = (ScriptName = "VerseEditorAccess"))
class UVerseEditorAccessLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** IDs of every registered Verse editor, available or not (see IsVerseEditorAvailable). */
	UFUNCTION(BlueprintCallable, Category = "Verse Editor")
	static UE_API TArray<FName> GetRegisteredVerseEditors();

	/** True if a Verse editor with this ID is registered and can open files right now. */
	UFUNCTION(BlueprintCallable, Category = "Verse Editor")
	static UE_API bool IsVerseEditorAvailable(FName EditorId);

	/** The saved preference; None means Default. */
	UFUNCTION(BlueprintCallable, Category = "Verse Editor")
	static UE_API FName GetPreferredVerseEditor();

	/** The Verse editor an open would use right now. */
	UFUNCTION(BlueprintCallable, Category = "Verse Editor")
	static UE_API FName GetActiveVerseEditor();

	/** Select and save the preferred Verse editor. None selects Default. Returns false if the ID is not registered. */
	UFUNCTION(BlueprintCallable, Category = "Verse Editor")
	static UE_API bool SetPreferredVerseEditor(FName EditorId);

	/** Open a .verse file exactly as a Content Browser double-click would. Line/Column are 1-based; 0 = none. */
	UFUNCTION(BlueprintCallable, Category = "Verse Editor")
	static UE_API bool OpenVerseFile(const FString& FilePath, int32 Line = 0, int32 Column = 0);

	/** What happened to the most recent open. */
	UFUNCTION(BlueprintCallable, Category = "Verse Editor")
	static UE_API FVerseEditorOpenResult GetLastVerseFileOpenResult();
};

#undef UE_API
