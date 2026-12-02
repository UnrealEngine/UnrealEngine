// Copyright Epic Games, Inc. All Rights Reserved.

#include "Entity.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "Items/EnvQueryItemType_Entity.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FEntityEQSModule : public IModuleInterface
{
public:
	AUTORTFM_DISABLE virtual void StartupModule() override
	{
		const UClass* EntityClass = verse::entity::StaticClass();
		if (!ensureMsgf(EntityClass != nullptr && EntityClass != UObject::StaticClass(), TEXT("EntityEQS: verse::entity is not bound at module startup. Entity queriers will use the actor item type.")))
		{
			return;
		}

		UEnvQueryManager::RegisterQuerierItemType(EntityClass, UEnvQueryItemType_Entity::StaticClass());
		RegisteredEntityClass = EntityClass;
	}

	AUTORTFM_DISABLE virtual void ShutdownModule() override
	{
		// Unregister with the cached class: Verse types can fail to return their class at shutdown.
		if (UObjectInitialized())
		{
			UEnvQueryManager::UnregisterQuerierItemType(RegisteredEntityClass.Get());
		}

		RegisteredEntityClass.Reset();
	}

private:
	TWeakObjectPtr<const UClass> RegisteredEntityClass;
};

IMPLEMENT_MODULE(FEntityEQSModule, EntityEQS)
