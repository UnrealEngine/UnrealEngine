// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorPerformanceTools.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FMetaHumanAnimatorToolsetModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        ToolsetClass = UMetaHumanAnimatorPerformanceTools::StaticClass();
        UToolsetRegistry::RegisterToolsetClass(ToolsetClass);
    }

    virtual void ShutdownModule() override
    {
        if (UObjectInitialized())
        {
            UToolsetRegistry::UnregisterToolsetClass(ToolsetClass);
        }
    }

private:
    TObjectPtr<UClass> ToolsetClass = nullptr;
};

IMPLEMENT_MODULE(FMetaHumanAnimatorToolsetModule, MetaHumanAnimatorToolset)
