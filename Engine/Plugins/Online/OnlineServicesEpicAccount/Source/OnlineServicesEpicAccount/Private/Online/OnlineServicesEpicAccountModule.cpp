// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/OnlineServicesEpicAccountModule.h"

#include "Modules/ModuleManager.h"
#include "Online/OnlineIdEpicAccount.h"
#include "Online/OnlineServicesEpicAccount.h"
#include "Online/OnlineServicesRegistry.h"

namespace UE::Online
{

class FOnlineServicesFactoryEpicAccount : public IOnlineServicesFactory
{
public:
	virtual ~FOnlineServicesFactoryEpicAccount() {}
	virtual TSharedPtr<IOnlineServices> Create(FName InInstanceName, FName InInstanceConfigName) override
	{
		TSharedPtr<FOnlineServicesEpicAccount> Result = MakeShared<FOnlineServicesEpicAccount>(InInstanceName, InInstanceConfigName);

		if (!Result->PreInit())
		{
			Result = nullptr;
		}

		return Result;
	}
};

int FOnlineServicesEpicAccountModule::GetRegistryPriority()
{
	return 0;
}

void FOnlineServicesEpicAccountModule::StartupModule()
{
	FModuleManager::Get().LoadModuleChecked("OnlineServicesInterface");
	FModuleManager::Get().LoadModuleChecked("OnlineServicesEpicCommon");

	FOnlineServicesRegistry::Get().RegisterServicesFactory(EOnlineServices::EpicAccount, MakeUnique<FOnlineServicesFactoryEpicAccount>(), GetRegistryPriority());

	static FOnlineAccountIdRegistryEpicAccount AccountIdRegistry;

	FOnlineIdRegistryRegistry::Get().RegisterAccountIdRegistry(EOnlineServices::EpicAccount, &AccountIdRegistry, GetRegistryPriority());
}

void FOnlineServicesEpicAccountModule::ShutdownModule()
{
	FOnlineServicesRegistry::Get().UnregisterServicesFactory(EOnlineServices::EpicAccount, GetRegistryPriority());

	FOnlineIdRegistryRegistry::Get().UnregisterAccountIdRegistry(EOnlineServices::EpicAccount, GetRegistryPriority());
}

/* UE::Online */ }

IMPLEMENT_MODULE(UE::Online::FOnlineServicesEpicAccountModule, OnlineServicesEpicAccount);
