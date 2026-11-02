// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorIdentityTools.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FMetaHumanAnimatorToolsetModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
		IdentityToolsetClass = UMetaHumanAnimatorIdentityTools::StaticClass();

		UToolsetRegistry::RegisterToolsetClass(IdentityToolsetClass);
    }

    virtual void ShutdownModule() override
    {
        if (UObjectInitialized())
        {
            UToolsetRegistry::UnregisterToolsetClass(IdentityToolsetClass);
        }
    }

private:
	TObjectPtr<UClass> IdentityToolsetClass = nullptr;
};

IMPLEMENT_MODULE(FMetaHumanAnimatorToolsetModule, MetaHumanAnimatorToolset)
