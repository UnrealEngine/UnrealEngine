// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Queries/RootEntitySyncQueries.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Editor.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityEditorModule.h"
#include "LevelEntity.h"
#include "Modules/ModuleManager.h"
#include "SceneGraphUtil.h"
#include "SimulationEntity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RootEntitySyncQueries)

void URootEntitySyncQueries::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	SetupQueries_AddRootEntityTags(DataStorage);
	SetupQueries_SyncLevelEditorScopeRoot(DataStorage);
}

void URootEntitySyncQueries::SetupQueries_AddRootEntityTags(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Add simulation/level entity tags to entity and hide it from the UI if it is a root entity"),
			FObserver::OnAdd<FTypedElementUObjectColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (const verse::entity* Entity = CastChecked<verse::entity>(ObjectColumn.Object.Get(), ECastCheckedType::NullAllowed))
				{
					if (Cast<verse::simulation_entity>(Entity))
					{
						Context.AddColumns<FSimulationEntityTag>(Row);
					}
					else if (Cast<verse::level_entity>(Entity))
					{
						Context.AddColumns<FLevelEntityTag>(Row);
					}

					if (UE::SceneGraphUtil::IsTopRootEntityInWorld(Entity))
					{
						Context.AddColumns<FHideRowFromUITag>(Row);
					}
				}
			})
		.Where()
			.All<FEntityTag>()
		.Compile());
}

void URootEntitySyncQueries::SetupQueries_SyncLevelEditorScopeRoot(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Refresh the level editor scope root when the editor world's level entity is added"),
			FObserver::OnAdd<FLevelEntityTag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				const verse::entity* LevelEntity = Cast<verse::entity>(ObjectColumn.Object.Get());
				const UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;

				// Level entities also exist in sublevels and in other worlds (PIE, prefab editor, thumbnails). Only the editor world's
				// persistent level roots the level editor's scope.
				if (!LevelEntity || !EditorWorld || LevelEntity->GetLevel() != EditorWorld->PersistentLevel)
				{
					return;
				}

				// The refresh writes scope data on the level editor's scope row, which is a direct storage change, so defer it until the
				// callback has finished. The world is resolved again in case the map changed in between.
				Context.PushCommand([]()
					{
						FEntityEditorModule* EntityEditorModule = FModuleManager::GetModulePtr<FEntityEditorModule>(TEXT("EntityEditor"));
						if (EntityEditorModule && GEditor)
						{
							EntityEditorModule->RefreshLevelEditorScopeRoot(GEditor->GetEditorWorldContext().World());
						}
					});
			})
		.Where()
			.All<FEntityTag>()
		.Compile());
}
