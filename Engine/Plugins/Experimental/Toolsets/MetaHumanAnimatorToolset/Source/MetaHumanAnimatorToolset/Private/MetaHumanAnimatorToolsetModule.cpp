// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorPerformanceTools.h"
#include "MetaHumanAnimatorIdentityTools.h"
#include "MetaHumanAnimatorExportTools.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FMetaHumanAnimatorToolsetModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
		PerformanceToolsetClass = UMetaHumanAnimatorPerformanceTools::StaticClass();
		IdentityToolsetClass = UMetaHumanAnimatorIdentityTools::StaticClass();
		ExportToolsetClass = UMetaHumanAnimatorExportTools::StaticClass();

		UToolsetRegistry::RegisterToolsetClass(PerformanceToolsetClass);
		UToolsetRegistry::RegisterToolsetClass(IdentityToolsetClass);
		UToolsetRegistry::RegisterToolsetClass(ExportToolsetClass);
    }

    virtual void ShutdownModule() override
    {
        if (UObjectInitialized())
        {
			UToolsetRegistry::UnregisterToolsetClass(PerformanceToolsetClass);
            UToolsetRegistry::UnregisterToolsetClass(IdentityToolsetClass);
			UToolsetRegistry::UnregisterToolsetClass(ExportToolsetClass);
        }
    }

private:
    TObjectPtr<UClass> PerformanceToolsetClass = nullptr;
	TObjectPtr<UClass> IdentityToolsetClass = nullptr;
	TObjectPtr<UClass> ExportToolsetClass = nullptr;
};

IMPLEMENT_MODULE(FMetaHumanAnimatorToolsetModule, MetaHumanAnimatorToolset)
