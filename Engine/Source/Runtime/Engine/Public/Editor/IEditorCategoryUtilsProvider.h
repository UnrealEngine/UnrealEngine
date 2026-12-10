// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/UnrealString.h"

#if WITH_EDITOR

class UStruct;

// Editor-side category-utils operations callable from the runtime Engine module.
// Only the FString GetCategoryDisplayString and (UStruct*, FString) IsCategoryHiddenFromClass
// overloads are exposed; the FCommonEditorCategory::EValue overload is not bridged.
class IEditorCategoryUtilsProvider
{
public:
	virtual ~IEditorCategoryUtilsProvider() = default;

	virtual FString GetCategoryDisplayString(const FString& UnsanitizedCategory) = 0;
	virtual bool IsCategoryHiddenFromClass(const UStruct* Class, const FString& Category) = 0;
};

extern ENGINE_API IEditorCategoryUtilsProvider* GEditorCategoryUtilsProvider;

#endif // WITH_EDITOR
