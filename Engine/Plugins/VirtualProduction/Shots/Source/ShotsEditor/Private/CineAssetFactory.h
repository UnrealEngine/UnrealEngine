// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Factories/Factory.h"
#include "CineAsset.h"

#include "CineAssetFactory.generated.h"

/** 
 * Factory class used to create new UCineAsset objects
 * Before creating a new Cine Asset, the factory will spawn a new window to configure the properties of the asset that is being created.
 */
UCLASS(hidecategories=Object)
class UCineAssetFactory : public UFactory
{
	GENERATED_BODY()

protected:
	UCineAssetFactory();

	// Begin UFactory Interface
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual bool CanCreateNew() const override;
	virtual bool ConfigureProperties() override;
	// End UFactory Interface

private:
	/** Transient CineAsset that will be configured by the user and used as a template for the actual asset created by this factory */
	UCineAsset* CineAssetToConfigure;
};
