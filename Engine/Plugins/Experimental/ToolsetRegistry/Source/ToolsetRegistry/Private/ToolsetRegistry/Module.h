// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "Modules/ModuleInterface.h"
#include "Logging/LogMacros.h"
#include "Templates/UniquePtr.h"

namespace UE::ToolsetRegistry
{
	class FToolsetRegistry;
	class FToolsetRegistrarImpl;
}
namespace UE::ToolsetRegistry::Internal { class FToolsetAsyncFunctionResultJsonConverter; }
namespace UE::AsyncFunctionResult { class ICaptureStepFactory; }

//
// FToolsetRegistryModule
//
TOOLSETREGISTRY_API DECLARE_LOG_CATEGORY_EXTERN(LogToolsetRegistry, Log, Log);

class FToolsetRegistryModule : public IModuleInterface
{
public:
	FToolsetRegistryModule();
	~FToolsetRegistryModule();

	// IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	UE::ToolsetRegistry::FToolsetRegistry* GetRegistry();

private:
	TUniquePtr<UE::ToolsetRegistry::FToolsetRegistry> Registry;
	TUniquePtr<UE::ToolsetRegistry::FToolsetRegistrarImpl> Registrar;
	TUniquePtr<UE::ToolsetRegistry::Internal::FToolsetAsyncFunctionResultJsonConverter> JsonConverter;
#if WITH_EDITOR
	TUniquePtr<UE::AsyncFunctionResult::ICaptureStepFactory> CaptureStepFactory;
#endif
};
