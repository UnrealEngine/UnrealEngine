// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SceneGraph/SceneGraphAnalyticsUtils.h"

#include "Containers/VersePath.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Entity.h"
#include "LevelEntity.h"
#include "SceneGraph/SceneGraphSettings.h"

namespace SceneGraphAnalyticsUtils
{
	DEFINE_LOG_CATEGORY(LogSceneGraphAnalyticsUtilsSubsystem);
	
	bool IsEntityInScene(const verse::entity* Entity)
	{
		if (!Entity)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "IsEntityOnScene: Entity is null");
			return false;
		}
		
		verse::entity* ParentEntity = Entity->GetParentNative();
		if (!ParentEntity)
		{
			return false;
		}

		if (ParentEntity->IsA(verse::level_entity::StaticClass()))
		{
			return true;
		}

		return IsEntityInScene(ParentEntity);
	}

	bool IsTopLevelEntity(const verse::entity* Entity)
	{
		if (!Entity)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "IsTopLevelEntity: Entity is null");
			return false;
		}

		verse::entity* ParentEntity = Entity->GetParentNative();
		return !ParentEntity || ParentEntity->IsA(verse::level_entity::StaticClass());
	}

	bool IsEntityABlueprint(verse::entity* Entity)
	{
		if (!Entity)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "IsEntityABlueprint: Entity is null");
			return false;
		}

		while (!Entity->HasAnyFlags(RF_ClassDefaultObject))
		{
			verse::entity* Archetype = Cast<verse::entity>(Entity->GetArchetype());
			if (!Archetype)
			{
				return false;
			}
			Entity = Archetype;
		}
		
		bool bIsDefaultEntity = Entity == verse::entity::StaticClass()->GetDefaultObject();
		return !bIsDefaultEntity && Entity->HasAnyFlags(RF_ClassDefaultObject) && !Entity->HasAnyFlags(RF_Transient);
	}

	bool IsEntityADefaultEntity(verse::entity* Entity)
	{
		if (!Entity)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "IsEntityADefaultEntity: Entity is null");
			return false;
		}

		while (!Entity->HasAnyFlags(RF_ClassDefaultObject))
		{
			verse::entity* Archetype = Cast<verse::entity>(Entity->GetArchetype());
			if (!Archetype)
			{
				return false;
			}
			Entity = Archetype;
		}
		
		return Entity == verse::entity::StaticClass()->GetDefaultObject();
	}

	bool IsComponentInScene(const verse::component* Component)
	{
		return Component ? IsEntityInScene(Component->GetEntity()) : false;
	}

	bool IsSceneGraphClassDomainOnAllowedList(const UClass* SceneGraphClass, const USceneGraphSettings* SceneGraphSettings)
	{
		if (!SceneGraphSettings)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "IsSceneGraphClassDomainOnAllowedList: SceneGraphSettings is null");
			return false;
		}
			
		return SceneGraphSettings->IsSceneGraphClassDomainOnAllowedList(SceneGraphClass);
	}

	bool ShouldSkipSceneGraphEntity(const UClass* SceneGraphEntityClass, const USceneGraphSettings* SceneGraphSettings)
	{
		if (!SceneGraphEntityClass)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "ShouldSkipSceneGraphEntity: SceneGraphEntityClass is null");
			return false;
		}
		
		if (!SceneGraphSettings)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "ShouldSkipSceneGraphEntity: SceneGraphSettings is null");
			return false;
		}

		return SceneGraphSettings->ShouldSkipSceneGraphEntity(SceneGraphEntityClass);
	}

	bool ShouldSkipSceneGraphComponent(const UClass* SceneGraphComponentClass, const USceneGraphSettings* SceneGraphSettings)
	{
		if (!SceneGraphComponentClass)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "ShouldSkipSceneGraphComponent: ShouldSkipSceneGraphComponent is null");
			return false;
		}
		
		if (!SceneGraphSettings)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "ShouldSkipSceneGraphComponent: SceneGraphSettings is null");
			return false;
		}

		return SceneGraphSettings->ShouldSkipSceneGraphComponent(SceneGraphComponentClass);
	}

	FString GetVersePathForTelemetry(verse::entity* Entity)
	{
		if (!Entity)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "GetVersePathForTelemetry: Entity is null");
			return "";
		}
		
		return GetVersePathForTelemetry(Entity->GetClass());
	}

	FString GetVersePathForTelemetry(const verse::component* Component)
	{
		if (!Component)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "GetVersePathForTelemetry: Component is null");
			return "";
		}
		
		return GetVersePathForTelemetry(Component->GetClass());
	}
	
	FString GetVersePathForTelemetry(UClass* Class)
	{
		if (!Class)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "GetVersePathForTelemetry: Class is null");
			return "";
		}
		
		UE::Core::FVersePath VersePath = Class->GetVersePath();
		FString ComponentVersePath = VersePath.ToString();

		return ComponentVersePath;
	}

	UClass* GetNearestEpicComponentParent(const verse::component* Component, const USceneGraphSettings* SceneGraphSettings)
	{
		if (!Component)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "GetNearestEpicComponentParent: Component is null");
			return nullptr;
		}
		
		UClass* ComponentClass = Component->GetClass();
		if (ComponentClass == verse::component::StaticClass())
		{
			return nullptr;
		}

		do
		{
			ComponentClass = ComponentClass->GetSuperClass();
		} while (ComponentClass && !IsSceneGraphClassDomainOnAllowedList(ComponentClass, SceneGraphSettings));

		return ComponentClass;
	}

	UClass* GetNearestEpicEntityParent(const verse::entity* Entity, const USceneGraphSettings* SceneGraphSettings)
	{
		if (!Entity)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "GetNearestEpicEntityParent: Entity is null");
			return nullptr;
		}
		
		return GetNearestEpicEntityParent(Entity->GetClass(), SceneGraphSettings);
	}
	
	UClass* GetNearestEpicEntityParent(UClass* SceneGraphEntityClass, const USceneGraphSettings* SceneGraphSettings)
	{
		if (!SceneGraphEntityClass)
		{
			UE_LOGF(LogSceneGraphAnalyticsUtilsSubsystem, Warning, "GetNearestEpicEntityParent: SceneGraphEntityClass is null");
			return nullptr;
		}
		
		UClass* EntityClass = SceneGraphEntityClass;
		if (EntityClass == verse::entity::StaticClass())
		{
			return EntityClass;
		}

		do
		{
			EntityClass = EntityClass->GetSuperClass();
		} while (EntityClass && !IsSceneGraphClassDomainOnAllowedList(EntityClass, SceneGraphSettings));

		return EntityClass;
	}
}
