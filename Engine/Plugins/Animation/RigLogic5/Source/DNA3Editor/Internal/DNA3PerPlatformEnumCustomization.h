// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IPropertyTypeCustomization.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

class IDetailCustomNodeBuilder;
class IPropertyHandle;
class UEnum;
class UScriptStruct;

// The one value a per-platform setting takes on a platform where Property, a per-platform member of the same object,
// resolves to PropertyValue, whatever the setting stores there: its dropdown for that platform shows Value, disabled.
struct FDNA3PerPlatformFixedChoice
{
	FName Property;
	int32 PropertyValue = 0;
	int32 Value = 0;
};

// A per-platform setting whose integers are the values of one enum: its struct, derived from FPerPlatformInt, the enum,
// and the choice another member of its object fixes, where one does.
struct FDNA3PerPlatformEnum
{
	const UScriptStruct* Struct = nullptr;
	const UEnum* Enum = nullptr;
	TOptional<FDNA3PerPlatformFixedChoice> FixedChoice;
};

// One entry of a per-platform integer's dropdown: the value stored and the name shown for it.
struct FDNA3PerPlatformChoice
{
	int32 Value = 0;
	FText Name;
};

namespace UE::DNA3Editor
{
	// Every per-platform setting of the plugin whose integers are an enum's: each is edited as that enum's dropdown, the
	// default's and each platform's, and stores the enumerator's value unchanged.
	DNA3EDITOR_API TArray<FDNA3PerPlatformEnum> PerPlatformEnums();

	// The enumerators of Enum the dropdown shows, in its order: every one but the hidden ones and the generated _MAX.
	DNA3EDITOR_API TArray<FDNA3PerPlatformChoice> ChoicesOf(const UEnum& Enum);

	// A LOD limit's choices for a rig of NumRigLODs LODs: "LOD 0" to its last LOD by number, then 255 as "Last LOD", the
	// value that names every rig's last LOD. A rig of 255 LODs or more lists LOD 0 to 254 by number.
	DNA3EDITOR_API TArray<FDNA3PerPlatformChoice> LODChoicesOf(uint32 NumRigLODs);

	// The rows of a per-platform integer, the default's and each platform's, each a dropdown over Choices; a held value no
	// choice holds is shown as its number and stays until another is chosen. IsEnabled gates every row; a platform's
	// dropdown FixedChoiceOf fixes is disabled and shows the fixed value, the stored one left as it is.
	DNA3EDITOR_API TSharedRef<IDetailCustomNodeBuilder> MakePerPlatformChoiceBuilder(TSharedRef<IPropertyHandle> StructHandle, TArray<FDNA3PerPlatformChoice> Choices, TAttribute<bool> IsEnabled, TOptional<FDNA3PerPlatformFixedChoice> FixedChoice = {});

	// The per-platform customization of a setting's struct: MakePerPlatformChoiceBuilder over ChoicesOf(*Setting.Enum) and
	// its FixedChoice.
	DNA3EDITOR_API TSharedRef<IPropertyTypeCustomization> MakePerPlatformEnumCustomization(const FDNA3PerPlatformEnum& Setting);

	// FixedChoice's Value for the dropdown of PlatformGroupName (NAME_None: the default) where every object StructHandle
	// edits holds FixedChoice's Property beside it, a per-platform member of its class, resolving for PlatformGroupName to
	// PropertyValue as FDNA3AssetSettings resolves it (GetValueForPlatform: the entry, the group's, the default); unset
	// otherwise, and where FixedChoice is.
	DNA3EDITOR_API TOptional<int32> FixedChoiceOf(const TOptional<FDNA3PerPlatformFixedChoice>& FixedChoice, const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName);

	// The handle of the value a per-platform property holds for PlatformGroupName, of its Default where that is NAME_None;
	// null where it holds none for that platform.
	DNA3EDITOR_API TSharedPtr<IPropertyHandle> FindPerPlatformValue(const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName);

	// Adds PlatformGroupName's value to a per-platform property, its Default's value, in one transaction; false where the
	// property holds no map or the added entry is not found.
	DNA3EDITOR_API bool AddPlatformOverride(const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName);

	// Removes PlatformGroupName's value from a per-platform property in one transaction; false where it holds none.
	DNA3EDITOR_API bool RemovePlatformOverride(const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName);
}
