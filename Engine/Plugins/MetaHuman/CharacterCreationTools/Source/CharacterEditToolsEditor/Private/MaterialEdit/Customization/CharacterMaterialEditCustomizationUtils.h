// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Misc/NotNull.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/NameTypes.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

class IPropertyHandle;

namespace UE::Character::Private
{
	/**
	 * Placeholder shown for an unset name (mesh / slot / property / parameter) in the material-edit type
	 * customizations. Uses NSLOCTEXT so it is self-contained (independent of the including file's
	 * LOCTEXT_NAMESPACE).
	 */
	FText GetNoneText();

	/** The FName value of InHandle as display text, or the GetNoneText() placeholder when unset/invalid. */
	FText GetNameValueText(const TSharedPtr<IPropertyHandle>& InHandle);

	/**
	 * Resolves the parameter names exposed by the materials of InSlots (each slot's material looked up via
	 * InConfigSet->ReferenceMeshes), restricted to the parameter kind written by InParameterType
	 * (Toggle/Scalar -> scalar, Vector -> vector, Texture -> texture).
	 *
	 * Shared by the direct-, UV-, and texture-selection-mapping customizations so each can scope its parameter
	 * combobox to the materials of an entry's own TargetMaterialSlots. The caller must resolve a valid config
	 * set first.
	 */
	TArray<FName> ResolveSlotMaterialParameterNames(
		TNotNull<const UCharacterMaterialEditConfigSet*> InConfigSet,
		TConstArrayView<FCharacterMaterialMeshSlot> InSlots,
		ECharacterMaterialEditParameterType InParameterType);
}
