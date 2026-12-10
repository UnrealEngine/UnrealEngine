// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Factories/Factory.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "FieldNotifyDataAssetInstanceFactory.generated.h"

class UFieldNotifyDataAsset;

/** Creates a FieldNotifyDataAsset that inherits from InitialParent, the way a material instance is created from its material. */
UCLASS(hidecategories = Object, collapsecategories, MinimalAPI)
class UFieldNotifyDataAssetInstanceFactory : public UFactory
{
	GENERATED_UCLASS_BODY()

	UPROPERTY()
	TObjectPtr<UFieldNotifyDataAsset> InitialParent;

	//~ Begin UFactory Interface
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual bool ShouldShowInNewMenu() const override;
	//~ End UFactory Interface
};
