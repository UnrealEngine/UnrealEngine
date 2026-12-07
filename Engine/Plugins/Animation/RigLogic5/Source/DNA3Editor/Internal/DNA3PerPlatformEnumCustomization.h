// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

class IPropertyHandle;
class UEnum;
class UScriptStruct;

// A per-platform setting whose integers are the values of one enum: its struct, derived from FPerPlatformInt, and the enum.
struct FDNA3PerPlatformEnum
{
	const UScriptStruct* Struct = nullptr;
	const UEnum* Enum = nullptr;
};

namespace UE::DNA3Editor
{
	// Every per-platform setting of the plugin whose integers are an enum's: each is edited as that enum's dropdown, the
	// default's and each platform's, and stores the enumerator's value unchanged.
	DNA3EDITOR_API TArray<FDNA3PerPlatformEnum> PerPlatformEnums();

	DNA3EDITOR_API TSharedRef<IPropertyTypeCustomization> MakePerPlatformEnumCustomization(const UEnum* Enum);

	// The handle of the value a per-platform property holds for PlatformGroupName, of its Default where that is NAME_None;
	// null where it holds none for that platform.
	DNA3EDITOR_API TSharedPtr<IPropertyHandle> FindPerPlatformValue(const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName);

	// Adds PlatformGroupName's value to a per-platform property, its Default's value, in one transaction; false where the
	// property holds no map or the added entry is not found.
	DNA3EDITOR_API bool AddPlatformOverride(const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName);

	// Removes PlatformGroupName's value from a per-platform property in one transaction; false where it holds none.
	DNA3EDITOR_API bool RemovePlatformOverride(const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName);
}
