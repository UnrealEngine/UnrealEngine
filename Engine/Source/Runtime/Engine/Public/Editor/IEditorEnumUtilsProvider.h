// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "UObject/NameTypes.h"
#include "Containers/UnrealString.h"

#if WITH_EDITOR

class UEnum;
class UUserDefinedEnum;
class FArchive;

// Editor-side user-defined-enum-utils operations callable from the runtime Engine module.
// Every member mirrors the corresponding FEnumEditorUtils static method (same signature).
class IEditorEnumUtilsProvider
{
public:
	virtual ~IEditorEnumUtilsProvider() = default;

	virtual void EnsureAllDisplayNamesExist(UUserDefinedEnum* Enum) = 0;
	virtual bool IsNameAvailebleForUserDefinedEnum(FName Name) = 0;
	virtual bool IsProperNameForUserDefinedEnumerator(const UEnum* Enum, FString NewName) = 0;
	virtual void PostEditUndo(UUserDefinedEnum* Enum) = 0;
	virtual int64 ResolveEnumerator(const UEnum* Enum, FArchive& Ar, int64 EnumeratorValue) = 0;
	virtual void UpdateAfterPathChanged(UEnum* Enum) = 0;
	virtual void UpgradeDisplayNamesFromMetaData(UUserDefinedEnum* Enum) = 0;
};

extern ENGINE_API IEditorEnumUtilsProvider* GEditorEnumUtilsProvider;

#endif // WITH_EDITOR
