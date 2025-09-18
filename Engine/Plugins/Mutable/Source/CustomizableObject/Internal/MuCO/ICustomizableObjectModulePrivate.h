// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"
#include "MuCO/ICustomizableObjectModule.h"

/**
 * The public interface of the CustomizableObject module
 */
class ICustomizableObjectModulePrivate : public ICustomizableObjectModule
{
public:
	static ICustomizableObjectModulePrivate& Get()
	{
		return FModuleManager::LoadModuleChecked<ICustomizableObjectModulePrivate>("CustomizableObject");
	}
	
	virtual TArray<TStrongObjectPtr<const UScriptStruct>> GetRegisteredExternalOperations() const = 0;
};

