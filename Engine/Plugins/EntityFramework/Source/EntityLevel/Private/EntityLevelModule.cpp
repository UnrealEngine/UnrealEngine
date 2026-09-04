// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Framework/EngineElementsLibrary.h"
#include "EntityTypedElementSupport.h"
#include "EntityProxyActor.h"
#include "LevelEntity.h"
#include "Modules/ModuleManager.h"
#include "PackedEntityPacking.h"


// Note: Just to be on the safe side, I'm temporarily changing this to inherit from IModuleInterface instead of IEntityCoreModule
//       I'm not 100% sure, but in my preflights I think having this inherit from IEntityCoreModule and calling IEntityCoreModule::StartupModule()
//       was causing the CppTests task to time out. I haven't been able to reproduce it locally, but it seems to happen pretty consistently on the build server.
//
//       Note: That the EntityLevel module was effectively just using the default module implementation anyway up until now,
//             because the IMPLEMENT_MODULE macro was using FDefaultModuleImpl by mistake. So essentially we're no worse off than we were before
class FEntityLevelModule : public IModuleInterface
{
public:

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FEntityLevelModule::StartupModule()
{
	#if WITH_EDITOR

	// Several components need to be able to forward selection to an owning AEntityProxyActor (if
	//  that is still used) while being unable to rely on the EntityLevel module. Hence this
	//  registration.
	UE::EntityTypedElementSupport::Private::RegisterEntitySelectionElementGetter([](const verse::entity* SelectionEntity)
	{
		if (!SelectionEntity)
		{
			return FTypedElementHandle();
		}

		if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			return UE::EntityTypedElementSupport::AcquireTypedElementHandle(SelectionEntity, /*bAllowCreate*/ true);
		}
		else
		{
			// Get entity proxy and return that
			ALevelEntity* LevelEntity = ALevelEntity::GetLevelEntityActor(SelectionEntity);
			AEntityProxyActor* ProxyActor = LevelEntity ? LevelEntity->GetEntityProxyFromEntity(SelectionEntity) : nullptr;
			if (ProxyActor)
			{
				return UEngineElementsLibrary::AcquireEditorActorElementHandle(ProxyActor);
			}
		}
		return FTypedElementHandle();
	});

	#endif

	#if WITH_EDITORONLY_DATA
	UE::EntityPacking::RegisterPackedEntityPacking();
	#endif
}

void FEntityLevelModule::ShutdownModule()
{
	#if WITH_EDITORONLY_DATA
	UE::EntityPacking::UnregisterPackedEntityPacking();
	#endif

	#if WITH_EDITOR
	// Passing nullptr here clears our handler
	UE::EntityTypedElementSupport::Private::RegisterEntitySelectionElementGetter(nullptr);
	#endif
}

IMPLEMENT_MODULE(FEntityLevelModule, EntityLevel);
