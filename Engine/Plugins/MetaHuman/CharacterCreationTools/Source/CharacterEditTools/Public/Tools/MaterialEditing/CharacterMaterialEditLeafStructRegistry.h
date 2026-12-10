// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Misc/NotNull.h"
#include "StructUtils/StructView.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#define UE_API CHARACTEREDITTOOLS_API

class UScriptStruct;

/** How the material edit property bag treats one struct type that counts as a single value. */
struct FCharacterMaterialEditLeafStruct
{
	/**
	 * Whether a direct mapping may name the value as its source. False for value types read by a mapping kind of
	 * their own, so the direct mapping comboboxes do not offer them.
	 */
	bool bDirectSource = true;

	/**
	 * The mapping kind whose comboboxes offer only the values registered with that kind (e.g.
	 * UCharacterMaterialEditTextureSynthesisMappings::LeafMappingKind). None unless a mapping kind's comboboxes filter by
	 * it; a value with None may still be read by a mapping of its own type, as the texture selection state is.
	 */
	FName MappingKind;

	/**
	 * Optional: brings a stored value in line with the config's default value when the config is re-read, for values
	 * whose members are config, not state (e.g. named custom texture entries). Returns true when it changed the value.
	 */
	TFunction<bool(FStructView InOutValue, FConstStructView InDefaults)> Reconcile;
};

/**
 * The struct types that the material edit property bag stores as one value instead of a grouping struct: the
 * option lists, state reconciliation and the details panel stop at them instead of descending into their members.
 * Seeded with FLinearColor and FCharacterMaterialEditTextureSelectionState; a module that defines another value
 * type registers it on startup and unregisters it on shutdown, because the registry keeps raw struct pointers.
 * Game thread only.
 */
class FCharacterMaterialEditLeafStructRegistry
{
public:
	UE_API static FCharacterMaterialEditLeafStructRegistry& Get();

	/** Registers InStruct as a leaf value, replacing an earlier registration of the same struct. */
	UE_API void Register(TNotNull<const UScriptStruct*> InStruct, FCharacterMaterialEditLeafStruct InLeafStruct = {});

	UE_API void Unregister(TNotNull<const UScriptStruct*> InStruct);

	/** The registration of InStruct, or null when InStruct is null or a grouping struct. */
	UE_API const FCharacterMaterialEditLeafStruct* Find(const UScriptStruct* InStruct) const;

	bool IsLeafValueStruct(const UScriptStruct* InStruct) const
	{
		return Find(InStruct) != nullptr;
	}

	/** Calls InFunction for every registered struct, in no particular order. */
	UE_API void ForEachLeafStruct(TFunctionRef<void(const UScriptStruct*, const FCharacterMaterialEditLeafStruct&)> InFunction) const;

private:
	FCharacterMaterialEditLeafStructRegistry();

	TMap<const UScriptStruct*, FCharacterMaterialEditLeafStruct> LeafStructs;
};

#undef UE_API
