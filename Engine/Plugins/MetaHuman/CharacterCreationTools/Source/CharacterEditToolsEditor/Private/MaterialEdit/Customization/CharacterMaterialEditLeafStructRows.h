// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "MaterialEdit/Customization/CharacterMaterialEditParameterDetails.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class IDetailChildrenBuilder;
class IDetailGroup;
class IPropertyHandle;
class UScriptStruct;

/** What a leaf struct row builder gets to add the rows of one value. References are only valid during the call. */
struct FCharacterMaterialEditLeafStructRowArgs
{
	/** The details helper that is building the panel, prepared with the config's mappings. */
	const FCharacterMaterialEditParameterDetails& Details;

	IDetailChildrenBuilder& ChildBuilder;

	/** The group to add the rows to; null adds them to ChildBuilder. */
	IDetailGroup* ParentGroup = nullptr;

	/** Handle of the struct property. */
	TSharedRef<IPropertyHandle> Handle;

	/** The property's dot-path in the config's property bag, as mappings name it. */
	FName Path;

	/** Optional host defaults for reset-to-default; may be empty. */
	const FCharacterMaterialEditParameterDetails::FMakePropertyReset& MakePropertyReset;
};

/**
 * Adds the rows of one leaf struct value. Returns false to leave the property on the host's ordinary row path, for
 * example when no mapping reads it, so Show Unmapped keeps its warning.
 */
using FCharacterMaterialEditLeafStructRowBuilder = TFunction<bool(const FCharacterMaterialEditLeafStructRowArgs&)>;

/**
 * Row builders of the leaf struct values (see FCharacterMaterialEditLeafStructRegistry) that the material edit
 * details panels draw with their own widgets. Seeded with FCharacterMaterialEditTextureSelectionState; structs
 * without a builder (e.g. FLinearColor) keep their property type customization. A module that registers a builder
 * unregisters it on shutdown, because the registry keeps raw struct pointers. Game thread only.
 */
class FCharacterMaterialEditLeafStructRowRegistry
{
public:
	static FCharacterMaterialEditLeafStructRowRegistry& Get();

	/** Registers the row builder of InStruct, replacing an earlier one. */
	void Register(TNotNull<const UScriptStruct*> InStruct, FCharacterMaterialEditLeafStructRowBuilder InBuilder);

	void Unregister(TNotNull<const UScriptStruct*> InStruct);

	/** The row builder of InStruct, or null when it has none. */
	const FCharacterMaterialEditLeafStructRowBuilder* Find(const UScriptStruct* InStruct) const;

private:
	FCharacterMaterialEditLeafStructRowRegistry();

	TMap<const UScriptStruct*, FCharacterMaterialEditLeafStructRowBuilder> Builders;
};

