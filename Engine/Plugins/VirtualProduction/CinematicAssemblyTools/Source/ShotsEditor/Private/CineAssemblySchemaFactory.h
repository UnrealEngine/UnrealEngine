// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Factories/Factory.h"
#include "CineAssemblySchema.h"

#include "CineAssemblySchemaFactory.generated.h"

/**
 * Factory class used to create new UCineAssemblySchema objects
 * Before creating a new assembly schema, the factory will spawn a window to configure the properties of the asset that is being created
 */
UCLASS(hidecategories = Object)
class UCineAssemblySchemaFactory : public UFactory
{
	GENERATED_BODY()

protected:
	UCineAssemblySchemaFactory();

	// Begin UFactory Interface
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual bool CanCreateNew() const override;
	virtual bool ConfigureProperties() override;
	// End UFactory Interface

private:
	/** The schema object that will be created by this factory and configured by the user */
	UCineAssemblySchema* SchemaToConfigure;
};
