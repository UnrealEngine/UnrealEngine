// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/NotNull.h"
#include "PropertyBagSchema.h"
#include "CharacterMaterialEditPropertyBagSchema.generated.h"

class UCharacterMaterialEditConfig;

/** Connects material config property bags to the hierarchy editor. */
UCLASS()
class UCharacterMaterialEditPropertyBagSchema : public UPropertyBagSchema
{
	GENERATED_BODY()

public:
	//~Begin UPropertyBagSchema interface
	virtual UPropertyBagHierarchyRoot* GetHierarchyRoot(const TArray<UObject*>& ObjectsWithProperty) const override;
	//~End UPropertyBagSchema interface

	/** Creates missing editor data without dirtying the asset during lifecycle initialization. */
	void InitializeHierarchy(TNotNull<UCharacterMaterialEditConfig*> Config) const;
};
