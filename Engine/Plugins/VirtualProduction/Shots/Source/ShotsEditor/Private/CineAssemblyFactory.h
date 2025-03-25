// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Factories/Factory.h"
#include "CineAssembly.h"

#include "CineAssemblyFactory.generated.h"

/** 
 * Factory class used to create new UCineAssembly objects
 * Before creating a new Cine Assembly, the factory will spawn a new window to configure the properties of the asset that is being created.
 */
UCLASS(hidecategories=Object)
class UCineAssemblyFactory : public UFactory
{
	GENERATED_BODY()

protected:
	UCineAssemblyFactory();

	// Begin UFactory Interface
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual bool CanCreateNew() const override;
	virtual bool ConfigureProperties() override;
	// End UFactory Interface

private:
	/** Transient CineAssembly that will be configured by the user and used as a template for the actual asset created by this factory */
	UCineAssembly* CineAssemblyToConfigure;
};
