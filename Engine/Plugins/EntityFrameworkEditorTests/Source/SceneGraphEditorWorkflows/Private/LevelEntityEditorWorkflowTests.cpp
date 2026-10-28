// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Containers/Array.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "LevelEntity.h"
#include "Misc/AutomationTest.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "LevelEntityEditorWorkflowTests"

namespace FLevelEntityEditorWorkflowTests
{
	BEGIN_DEFINE_SPEC(FLevelEntityEditorWorkflowTestFixture, "SceneGraph.EditorWorkflows", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		ALevelEntity* LevelEntityActor = nullptr;
		verse::entity* Root = nullptr;
		verse::entity* Child = nullptr;

		TTypedElement<ITypedElementWorldInterface> GetWorldElement(TNotNull<const verse::entity*> Entity)
		{
			const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, /*bAllowCreate*/true);
			return UTypedElementRegistry::GetInstance()->GetElement<ITypedElementWorldInterface>(Handle);
		}

	END_DEFINE_SPEC(FLevelEntityEditorWorkflowTestFixture)

	void FLevelEntityEditorWorkflowTestFixture::Define()
	{
		bEnableSkipIfError = true;

		Describe("Level Entity", [this]()
		{
			BeforeEach([this]()
			{
				UWorld* World = GEditor->GetEditorWorldContext().World();
				if (!TestNotNull(TEXT("Editor world"), World))
				{
					return;
				}

				LevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel);
				Root = LevelEntityActor->GetLevelEntity();
				Child = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World));
				TestNotNull(TEXT("Child entity"), Child);
			});

			AfterEach([this]()
			{
				if (LevelEntityActor && Child)
				{
					LevelEntityActor->DestroyEntity(Child);
				}
				LevelEntityActor = nullptr;
				Root = nullptr;
				Child = nullptr;
			});

			It("The level entity displays the level's name", [this]()
			{
				const FText DisplayName = UE::SceneGraphEditorUtil::GetLevelEntityDisplayNameText(CastChecked<verse::level_entity>(Root));
				TestEqual(TEXT("Display name is the level package's short name"), DisplayName.ToString(), FPackageName::GetShortName(LevelEntityActor->GetLevel()->GetPackage()));
			});

			It("The level entity cannot be renamed", [this]()
			{
				TestFalse(TEXT("CanRenameEntity(level entity)"), UE::SceneGraphUtil::CanRenameEntity(Root));
				TestTrue(TEXT("CanRenameEntity(child)"), UE::SceneGraphUtil::CanRenameEntity(Child));
			});

			It("The level entity cannot be grouped under a new entity", [this]()
			{
				const TNotNull<verse::entity*> RootEntities[] = { Root };
				const TNotNull<verse::entity*> ChildEntities[] = { Child };

				TestFalse(TEXT("CanGroupEntities(level entity)"), UE::SceneGraphUtil::CanGroupEntities(RootEntities));
				TestTrue(TEXT("CanGroupEntities(child)"), UE::SceneGraphUtil::CanGroupEntities(ChildEntities));
			});

			It("The level entity cannot be turned into a prefab", [this]()
			{
				const TNotNull<verse::entity*> RootEntities[] = { Root };
				const TNotNull<verse::entity*> ChildEntities[] = { Child };

				TestFalse(TEXT("CanCreatePrefabFromEntities(level entity)"), UE::SceneGraphUtil::CanCreatePrefabFromEntities(RootEntities));
				TestTrue(TEXT("CanCreatePrefabFromEntities(child)"), UE::SceneGraphUtil::CanCreatePrefabFromEntities(ChildEntities));
			});

			It("The level entity's typed element refuses delete, move, duplicate and copy", [this]()
			{
				TTypedElement<ITypedElementWorldInterface> RootElement = GetWorldElement(Root);
				TTypedElement<ITypedElementWorldInterface> ChildElement = GetWorldElement(Child);
				if (!TestTrue(TEXT("Level entity world element"), RootElement.IsSet()) || !TestTrue(TEXT("Child world element"), ChildElement.IsSet()))
				{
					return;
				}

				TestFalse(TEXT("CanDeleteElement(level entity)"), RootElement.CanDeleteElement());
				TestFalse(TEXT("CanMoveElement(level entity)"), RootElement.CanMoveElement(ETypedElementWorldType::Editor));
				TestFalse(TEXT("CanDuplicateElement(level entity)"), RootElement.CanDuplicateElement());
				TestFalse(TEXT("CanCopyElement(level entity)"), RootElement.CanCopyElement());

				TestTrue(TEXT("CanDeleteElement(child)"), ChildElement.CanDeleteElement());
				TestTrue(TEXT("CanMoveElement(child)"), ChildElement.CanMoveElement(ETypedElementWorldType::Editor));
				TestTrue(TEXT("CanDuplicateElement(child)"), ChildElement.CanDuplicateElement());
				TestTrue(TEXT("CanCopyElement(child)"), ChildElement.CanCopyElement());
			});
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
