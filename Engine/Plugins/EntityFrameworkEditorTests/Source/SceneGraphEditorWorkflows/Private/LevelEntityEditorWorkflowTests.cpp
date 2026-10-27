// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "LevelEntity.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "LevelEntityEditorWorkflowTests"

namespace FLevelEntityEditorWorkflowTests
{
	BEGIN_DEFINE_SPEC(FLevelEntityEditorWorkflowTestFixture, "SceneGraph.EditorWorkflows", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	END_DEFINE_SPEC(FLevelEntityEditorWorkflowTestFixture)

	void FLevelEntityEditorWorkflowTestFixture::Define()
	{
		bEnableSkipIfError = true;

		Describe("Level Entity", [this]()
		{
			It("The level entity displays the level's name", [this]()
			{
				UWorld* World = GEditor->GetEditorWorldContext().World();
				if (!TestNotNull(TEXT("Editor world"), World))
				{
					return;
				}

				ULevel* Level = World->PersistentLevel;
				TNotNull<ALevelEntity*> LevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(Level);

				const FText DisplayName = UE::SceneGraphEditorUtil::GetLevelEntityDisplayNameText(CastChecked<verse::level_entity>(LevelEntityActor->GetLevelEntity()));
				TestEqual(TEXT("Display name is the level package's short name"), DisplayName.ToString(), FPackageName::GetShortName(Level->GetPackage()));
			});

			It("The level entity cannot be renamed", [this]()
			{
				UWorld* World = GEditor->GetEditorWorldContext().World();
				if (!TestNotNull(TEXT("Editor world"), World))
				{
					return;
				}

				TNotNull<ALevelEntity*> LevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel);
				verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World));
				if (!TestNotNull(TEXT("Entity"), Entity))
				{
					return;
				}

				TestFalse(TEXT("CanRenameEntity(level entity)"), UE::SceneGraphUtil::CanRenameEntity(LevelEntityActor->GetLevelEntity()));
				TestTrue(TEXT("CanRenameEntity(child)"), UE::SceneGraphUtil::CanRenameEntity(Entity));

				LevelEntityActor->DestroyEntity(Entity);
			});
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
