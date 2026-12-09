// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/OnlineServicesEpicGameModule.h"

#include "Modules/ModuleManager.h"
#include "Online/OnlineIdEpicGame.h"
#include "Online/OnlineServicesEpicGame.h"
#include "Online/OnlineServicesRegistry.h"
#include "Online/SessionsEpicGame.h"

namespace UE::Online
{

class FOnlineServicesFactoryEpicGame : public IOnlineServicesFactory
{
public:
	virtual ~FOnlineServicesFactoryEpicGame() {}
	virtual TSharedPtr<IOnlineServices> Create(FName InInstanceName, FName InInstanceConfigName) override
	{
		TSharedPtr<FOnlineServicesEpicGame> Result = MakeShared<FOnlineServicesEpicGame>(InInstanceName, InInstanceConfigName);

		if (!Result->PreInit())
		{
			Result = nullptr;
		}

		return Result;
	}
};

int FOnlineServicesEpicGameModule::GetRegistryPriority()
{
	return 0;
}

void FOnlineServicesEpicGameModule::StartupModule()
{
	FModuleManager::Get().LoadModuleChecked(TEXT("OnlineServicesEpicCommon"));

	FOnlineServicesRegistry::Get().RegisterServicesFactory(EOnlineServices::EpicGame, MakeUnique<FOnlineServicesFactoryEpicGame>(), GetRegistryPriority());

	static FOnlineAccountIdRegistryEpicGame AccountIdRegistry(EOnlineServices::EpicGame);
	FOnlineIdRegistryRegistry::Get().RegisterAccountIdRegistry(EOnlineServices::EpicGame, &AccountIdRegistry, GetRegistryPriority());

	static FOnlineSessionIdRegistryEpicGame SessionIdRegistry(EOnlineServices::EpicGame);
	FOnlineIdRegistryRegistry::Get().RegisterSessionIdRegistry(EOnlineServices::EpicGame, &SessionIdRegistry, GetRegistryPriority());

	static FOnlineSessionInviteIdRegistryEpicGame SessionInviteIdRegistry(EOnlineServices::EpicGame);
	FOnlineIdRegistryRegistry::Get().RegisterSessionInviteIdRegistry(EOnlineServices::EpicGame, &SessionInviteIdRegistry, GetRegistryPriority());
}

void FOnlineServicesEpicGameModule::ShutdownModule()
{
	FOnlineServicesRegistry::Get().UnregisterServicesFactory(EOnlineServices::EpicGame, GetRegistryPriority());

	FOnlineIdRegistryRegistry::Get().UnregisterAccountIdRegistry(EOnlineServices::EpicGame, GetRegistryPriority());
}

/* UE::Online */ }

IMPLEMENT_MODULE(UE::Online::FOnlineServicesEpicGameModule, OnlineServicesEpicGame);
