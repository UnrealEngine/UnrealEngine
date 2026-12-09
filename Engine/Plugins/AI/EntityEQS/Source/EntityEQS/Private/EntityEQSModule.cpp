// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Entity.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "Items/EnvQueryItemType_Entity.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

class FEntityEQSModule : public IModuleInterface
{
public:
	AUTORTFM_DISABLE virtual void StartupModule() override
	{
		// Register the native base of verse::entity: Verse binds verse::entity after this module can start, and every entity derives from UBaseEntity.
		UEnvQueryManager::RegisterQuerierItemType(UBaseEntity::StaticClass(), UEnvQueryItemType_Entity::StaticClass());
	}

	AUTORTFM_DISABLE virtual void ShutdownModule() override
	{
		// UnregisterQuerierItemType reads the weak class pointers of the registry, which needs the UObject system.
		if (UObjectInitialized())
		{
			UEnvQueryManager::UnregisterQuerierItemType(UBaseEntity::StaticClass());
		}
	}
};

IMPLEMENT_MODULE(FEntityEQSModule, EntityEQS)
