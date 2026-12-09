// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"
#include "PropertyAccessNodeFactory.h"

class FPropertyAccessNodeModule : public IModuleInterface
{
public:
	// IModuleInterface interface
	virtual void StartupModule() override
	{
		PropertyAccessNodeFactory = MakeShared<FPropertyAccessNodeFactory>();
		FEdGraphUtilities::RegisterVisualNodeFactory(PropertyAccessNodeFactory);
	}

	virtual void ShutdownModule() override
	{
		FEdGraphUtilities::UnregisterVisualNodeFactory(PropertyAccessNodeFactory);
	}

	TSharedPtr<FPropertyAccessNodeFactory> PropertyAccessNodeFactory;
};

IMPLEMENT_MODULE(FPropertyAccessNodeModule, PropertyAccessNode)
