// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCO/ICustomizableObjectModule.h"

#include "Modules/ModuleManager.h"

namespace UE::Mutable
{
	struct FExternalOperation;
}


class ICustomizableObjectModulePrivate : public ICustomizableObjectModule
{
public:
	static ICustomizableObjectModulePrivate& Get()
	{
		return FModuleManager::LoadModuleChecked<ICustomizableObjectModulePrivate>("CustomizableObject");
	}
	
	virtual TArray<TStrongObjectPtr<const UScriptStruct>> GetRegisteredExternalOperations() const = 0;
};


CUSTOMIZABLEOBJECT_API bool ContainsUObject(const UE::Mutable::FExternalOperation& Operation, const UScriptStruct*& OutExternalType);

