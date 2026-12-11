// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#pragma once

#include "Modules/ModuleInterface.h"
#include "Logging/LogMacros.h"
#include "Containers/Array.h"
#include "Misc/NotNull.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class UClass;

namespace UE::ToolsetRegistry
{
	class FToolsetRegistry;
	class FToolsetRegistrarImpl;
}
namespace UE::ToolsetRegistry::Internal { class FToolsetAsyncFunctionResultJsonConverter; }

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

	// Adds a registry made with EToolsetManifestBaking::Baked to the ones the cook bakes, for as long as it lives.
	void AddRegistryToBake(const TSharedRef<UE::ToolsetRegistry::FToolsetRegistry>& RegistryToBake);

	// Whether the shared registry or a live registry added with AddRegistryToBake has ToolsetClass's toolset registered.
	bool IsRegisteredInRegistryToBake(TNotNull<const UClass*> ToolsetClass) const;

private:
	TUniquePtr<UE::ToolsetRegistry::FToolsetRegistry> Registry;
	TArray<TWeakPtr<UE::ToolsetRegistry::FToolsetRegistry>> RegistriesToBake;
	TUniquePtr<UE::ToolsetRegistry::FToolsetRegistrarImpl> Registrar;
	TUniquePtr<UE::ToolsetRegistry::Internal::FToolsetAsyncFunctionResultJsonConverter> JsonConverter;
};
