// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"

class FProperty;
class UScriptStruct;

/** Settings window category and description of one user pref. Declare with SUBMITTOOL_USERPREF_INFO. */
struct FSubmitToolUserPrefInfo
{
	SUBMITTOOLCORE_API FSubmitToolUserPrefInfo(UScriptStruct* (*InGetStruct)(), const TCHAR* InPropertyName, const TCHAR* InCategory, const TCHAR* InDescription);

	UScriptStruct* (*GetStruct)();
	const TCHAR* PropertyName;
	const TCHAR* Category;
	const TCHAR* Description;
};

/**
 * Declares the Settings window category and description of a user pref.
 * Use inside the USTRUCT body right after the UPROPERTY, followed by a semicolon.
 */
#define SUBMITTOOL_USERPREF_INFO(PropertyName, InCategory, InDescription) \
	static_assert(sizeof(PropertyName) > 0); \
	static inline const FSubmitToolUserPrefInfo PropertyName##_UserPrefInfo{ &StaticStruct, TEXT(#PropertyName), TEXT(InCategory), TEXT(InDescription) }

/** User prefs structs listed in the Settings window. */
class FSubmitToolUserPrefsRegistry
{
public:
	struct FStructEntry
	{
		const UScriptStruct* Struct;
		TFunction<void*()> GetInstance;
		TFunction<void()> Save;
	};

	/** Call from the prefs Initialize(). */
	SUBMITTOOLCORE_API static void RegisterStruct(const UScriptStruct* InStruct, TFunction<void*()> InGetInstance, TFunction<void()> InSave);
	SUBMITTOOLCORE_API static const TArray<FStructEntry>& GetStructs();
	SUBMITTOOLCORE_API static void SaveAll();

	SUBMITTOOLCORE_API static void RegisterInfo(const FSubmitToolUserPrefInfo* InInfo);
	SUBMITTOOLCORE_API static const FSubmitToolUserPrefInfo* FindInfo(const UScriptStruct* InStruct, const FProperty* InProperty);

private:
	static TArray<FStructEntry>& GetMutableStructs();
	static TArray<const FSubmitToolUserPrefInfo*>& GetInfos();
};
