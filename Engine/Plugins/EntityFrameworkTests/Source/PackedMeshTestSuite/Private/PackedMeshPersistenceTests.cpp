// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// ============================================================================================================================================================================================
// UPackedMesh persistence - Test Suite (SceneGraph.PackedMesh.Persistence)
//
// Covers saving and reloading packed meshes inlined in a map or standalone, and their wrapper paths.
// Fixture: transient editor world saved to /Temp under a unique name, fully unloaded, then reloaded from disk.
// Editor context only: UPackageTools::UnloadPackages cannot unload a package outside the editor.
//
// Tests (11):
// +-------+-----------------------------------------------------------------------------------+----------------------------------------------------------+--------+----------------------------+
// | Group | Test                                                                              | What it verifies                                         | World  | Packed mesh                |
// +-------+-----------------------------------------------------------------------------------+----------------------------------------------------------+--------+----------------------------+
// | 1     | KeepsAnInlinedPackedMeshAcrossAMapSaveAndReload                                   | Map save+reload -> inlined mesh kept, no soft path       | Editor | Builder, inlined           |
// | 1     | KeepsResolvingAnInlinedPackedMeshWhoseEntityWasRenamedBeforeTheSave               | Rename entity, save, reload -> mesh still resolves       | Editor | Builder, inlined           |
// | 1     | KeepsTheAssetPathOfAStandalonePackedMeshAcrossAMapSaveAndReload                   | Map save+reload -> standalone path, asset collected      | Editor | Builder, standalone        |
// | 1     | DropsAStandaloneAssetPathWhenAnInlinedPackedMeshIsSetAndKeepsItDroppedWhenCleared | Set inlined then clear -> path dropped and stays empty   | Editor | Builder, inline+standalone |
// | 1     | ClearsARecordedPathOnAnInlinedWrapperOnLoad                                       | Inlined wrapper + stale path, PostLoad -> path cleared   | Editor | Builder, inline+standalone |
// | 1     | DropsTheCachedInlinedPackedMeshWhenAStandaloneStateIsLoadedOverIt                 | Cached inlined mesh, standalone state read -> dropped    | Editor | Builder, inline+standalone |
// | 1     | DropsACachedStandalonePackedMeshWhenAnInlinedStateIsLoadedOverIt                  | Cached standalone, inlined + stale path read -> dropped  | Editor | Builder, inline+standalone |
// | 1     | WarnsWhenAWrapperIsCreatedFromAnArchetypeHoldingAnInlinedPackedMesh               | Instance from archetype with inlined mesh -> none, warns | Editor | Builder, inlined           |
// | 1     | DoesNotWarnForAWrapperCreatedFromItsClassDefaults                                 | Plain wrapper from class defaults, load -> no warning    | Editor | Builder, inlined           |
// | 1     | CompletesAnAsyncLoadOfAnInlinedPackedMesh                                         | AsyncLoad on inlined wrapper -> loaded, delegate once    | Editor | Builder, inlined           |
// | 1     | KeepsABatchsPawnIgnoringCollisionResponseAcrossAnAssetSaveAndReload               | Asset save+reload -> world sweep blocks, Pawn ignored    | Editor | Builder, standalone        |
// +-------+-----------------------------------------------------------------------------------+----------------------------------------------------------+--------+----------------------------+
//
// ============================================================================================================================================================================================

#include "Assets/AssetTypes.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/HitResult.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "Entity.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "LevelEntity.h"
#include "Math/Transform.h"
#include "PackedMesh.h"
#include "PackedMeshBuilder.h"
#include "PackedMeshTestHelpers.h"
#include "MeshEntityComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Templates/SharedPointer.h"
#include "TransformEntityComponent.h"
#include "UObject/Object.h"
#include "UObject/UObjectArchetypeHelper.h"
#include "UObject/ObjectMacros.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "VersePackedMesh.h"

#if WITH_EDITOR
#include "PackageTools.h"
#endif

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

namespace FPackedMeshPersistenceTests
{
	BEGIN_DEFINE_SPEC(FPackedMeshPersistenceSpec, "SceneGraph.PackedMesh.Persistence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		UStaticMesh* CubeMesh = nullptr;
		FString PackageName;
		FString Filename;
		UPackage* WorldPackage = nullptr;
		UWorld* World = nullptr;
		UPackage* ReloadedPackage = nullptr;
		UPackage* StandaloneAssetPackage = nullptr;
		UPackage* AssetPackage = nullptr;
		FString AssetFilename;

		/**
		 * A packed mesh entity under the level entity, without its packed mesh yet. It joins the level entity through the actor, as editor placement does, so
		 * the actor is persistent and a save exercises the entity's own content alone.
		 */
		verse::entity* ConstructPackedMeshEntity()
		{
			ULevel* Level = World->PersistentLevel;
			ALevelEntity* LevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(Level);
			verse::entity* LevelEntity = LevelEntityActor->GetLevelEntity();
			verse::entity* PackedMeshEntity = UE::SceneGraphAPI::ConstructEntity(LevelEntity, verse::entity::StaticClass(), FName("PackedMeshEntity"));
			const FTransform EntityLocalTransform = FTransform::Identity;
			UE::SceneGraphAPI::AddTransformComponent(PackedMeshEntity, &EntityLocalTransform);
			LevelEntityActor->AddEntity(PackedMeshEntity);
			return PackedMeshEntity;
		}

		/**
		 * Same shape as the PCG node's output: a packed mesh entity (see ConstructPackedMeshEntity), a packed mesh inlined in it and a
		 * mesh_component whose packed_mesh wrapper holds that packed mesh.
		 */
		verse::entity* MakeInlinedPackedMeshEntity(int32 NumInstances)
		{
			verse::entity* PackedMeshEntity = ConstructPackedMeshEntity();

			TArray<FTransform> Transforms;
			for (int32 Index = 0; Index < NumInstances; ++Index)
			{
				Transforms.Add(FTransform(FQuat::Identity, FVector(200.0 * Index, 0.0, 0.0)));
			}
			UPackedMesh* PackedMesh = UE::PackedMeshTests::BuildPackedMesh(PackedMeshEntity, CubeMesh, Transforms);
			if (PackedMesh == nullptr)
			{
				return nullptr;
			}

			verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(PackedMeshEntity, NAME_None, RF_Transactional);
			verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(MeshComponent, NAME_None, RF_Transactional);
			Wrapper->SetInlinedPackedMesh(PackedMesh);
			MeshComponent->Mesh.Init(Wrapper, MeshComponent);
			TestTrue(TEXT("Mesh component resolves the inlined packed mesh before the save"), MeshComponent->GetUEAsset() == PackedMesh);
			UE::SceneGraphAPI::AddComponent(PackedMeshEntity, MeshComponent);
			return PackedMeshEntity;
		}

		/** A standalone packed mesh of one cube in its own package, as a Content Browser asset is; kept in memory only. */
		UPackedMesh* MakeStandalonePackedMesh()
		{
			StandaloneAssetPackage = CreatePackage(*(PackageName + TEXT("_StandaloneAsset")));
			StandaloneAssetPackage->MarkAsFullyLoaded();
			FPackedMeshBuildInput Input;
			FPackedMeshBuildInput::FInstance& Instance = Input.Instances.AddDefaulted_GetRef();
			Instance.Mesh = CubeMesh;
			Instance.Transform = FTransform::Identity;
			return FPackedMeshBuilder::Build(Input, StandaloneAssetPackage, TEXT("StandaloneAsset"));
		}

		/** Saves the map with the root selection FEditorFileUtils::SaveWorld uses. */
		bool SaveWorld()
		{
			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Standalone;
			SaveArgs.bSlowTask = false;
			SaveArgs.bWarnOfLongFilename = false;
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename), true);
			return UPackage::Save(WorldPackage, World, *Filename, SaveArgs).IsSuccessful();
		}

		/** Tears the authored world down completely so the reload cannot be satisfied by objects that never left memory. */
		bool UnloadAuthoredWorld()
		{
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
			World->MarkAsGarbage();
			World = nullptr;

			FText ErrorMessage;
			const bool bUnloaded = UPackageTools::UnloadPackages({ WorldPackage }, ErrorMessage, /*bUnloadDirtyPackages*/ true);
			WorldPackage = nullptr;
			return bUnloaded && FindPackage(nullptr, *PackageName) == nullptr;
		}

		static verse::entity* FindPackedMeshEntity(verse::entity* Parent)
		{
			verse::entity* Found = nullptr;
			ForEachObjectWithOuter(Parent, [&Found](UObject* Object)
			{
				if (Found == nullptr && Object->GetName().StartsWith(TEXT("PackedMeshEntity")))
				{
					Found = Cast<verse::entity>(Object);
				}
			}, EGetObjectsFlags::None);
			return Found;
		}

		static int32 CountInlinedPackedMeshes(verse::entity* Entity)
		{
			int32 Count = 0;
			ForEachObjectWithOuter(Entity, [&Count](UObject* Object)
			{
				if (Object->IsA<UPackedMesh>())
				{
					++Count;
				}
			}, EGetObjectsFlags::IncludeNestedObjects);
			return Count;
		}

		/**
		 * An inlined packed mesh is a subobject of its entity, not an asset, so the wrapper carries no soft path for it: the
		 * path would name a subobject of the entity's own package, which generic asset walks either ensure on
		 * (verse::Assets::CollectReferencedAssets, feeding Entity Streaming) or report as a self-dependency. The component
		 * still resolves the packed mesh through the wrapper's hard reference, which is where its render and physics states
		 * get it from.
		 */
		void TestResolvesWithoutASoftPath(verse::mesh_component* MeshComponent, const UPackedMesh* PackedMesh)
		{
			verse::packed_mesh* Wrapper = Cast<verse::packed_mesh>(MeshComponent->Mesh.Get().Get());
			if (!TestNotNull(TEXT("packed_mesh wrapper"), Wrapper))
			{
				return;
			}
			TestTrue(TEXT("Wrapper holds the inlined packed mesh"), Wrapper->GetInlinedPackedMesh() == PackedMesh);
			TestTrue(TEXT("Mesh component resolves the inlined packed mesh"), MeshComponent->GetUEAsset() == PackedMesh);
			TestTrue(TEXT("Wrapper records no asset path"), Wrapper->GetSoftObjectPath().IsNull());
			TestTrue(TEXT("Wrapper soft pointer is null"), Wrapper->GetSoftObjectPtr().IsNull());

			// CollectReferencedAssets only adds a wrapper whose soft path is non-null; an inlined packed mesh's null path
			// means it is never considered in the first place, so the walk collects nothing rather than filtering it out.
			TArray<TObjectPtr<UVerseAssetPtr>> ReferencedAssets;
			verse::Assets::CollectReferencedAssets(MeshComponent, ReferencedAssets);
			TestEqual(TEXT("The inlined packed mesh's wrapper is never collected"), ReferencedAssets.Num(), 0);

			// Reading the null path above must not drop the cached inlined packed mesh, which no path resolves to.
			TestTrue(TEXT("Wrapper keeps the inlined packed mesh cached after its path is read"), Wrapper->Get(false) == PackedMesh);
		}

		/** Sweeps a 10 cm sphere straight down through the origin against Channel; unlike the shared SweepDownAt, the channel is not fixed to ECC_WorldStatic. */
		bool SweepAtOriginOnChannel(ECollisionChannel Channel, FHitResult& OutHit)
		{
			const FVector Start(0.0, 0.0, 500.0);
			const FVector End(0.0, 0.0, -500.0);
			FCollisionQueryParams Params(SCENE_QUERY_STAT(PackedMeshPersistenceTests), /*bInTraceComplex=*/false);
			return World->SweepSingleByChannel(OutHit, Start, End, FQuat::Identity, Channel, FCollisionShape::MakeSphere(10.f), Params);
		}
	END_DEFINE_SPEC(FPackedMeshPersistenceSpec)

	void FPackedMeshPersistenceSpec::Define()
	{
		BeforeEach([this]()
		{
			CubeMesh = UE::PackedMeshTests::LoadCube();

			PackageName = FString::Printf(TEXT("/Temp/PackedMeshPersistence/World_%s"), *FGuid::NewGuid().ToString());
			Filename = FPackageName::LongPackageNameToFilename(PackageName, TEXT(".umap"));
			// A file left behind by an aborted run would make the fresh package look partially loaded, and SavePackage refuses those.
			IFileManager::Get().Delete(*Filename, false, true, true);

			WorldPackage = CreatePackage(*PackageName);
			WorldPackage->MarkAsFullyLoaded();
			// Named after its package like any saved map: a world named otherwise is renamed on load, which would move every
			// object under it away from the paths recorded before the save.
			World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*FPackageName::GetShortName(PackageName)), WorldPackage, /*bAddToRoot*/ false);
			// A new map gets these flags from the editor; a map save harvests from RF_Standalone roots.
			World->SetFlags(RF_Public | RF_Standalone);
			// World::Tick asserts without a registered world context; a bare CreateWorld does not add one.
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(World->WorldType);
			WorldContext.SetCurrentWorld(World);
		});

		AfterEach([this]()
		{
			if (World != nullptr)
			{
				World->DestroyWorld(false);
				GEngine->DestroyWorldContext(World);
				World->MarkAsGarbage();
				World = nullptr;
			}

			TArray<UPackage*> PackagesToUnload;
			if (WorldPackage != nullptr)
			{
				PackagesToUnload.Add(WorldPackage);
			}
			if (ReloadedPackage != nullptr)
			{
				PackagesToUnload.Add(ReloadedPackage);
			}
			if (StandaloneAssetPackage != nullptr)
			{
				PackagesToUnload.Add(StandaloneAssetPackage);
			}
			// Only reached when a test's own happy path did not already unload and null this out; that path avoids
			// unloading twice by nulling AssetPackage itself once it is done with it.
			if (AssetPackage != nullptr)
			{
				PackagesToUnload.Add(AssetPackage);
			}
			if (!PackagesToUnload.IsEmpty())
			{
				FText ErrorMessage;
				UPackageTools::UnloadPackages(PackagesToUnload, ErrorMessage, /*bUnloadDirtyPackages*/ true);
			}
			WorldPackage = nullptr;
			ReloadedPackage = nullptr;
			StandaloneAssetPackage = nullptr;
			AssetPackage = nullptr;

			IFileManager::Get().Delete(*Filename, false, true, true);
			// A saved asset package's file lives under /Temp regardless of which test wrote it, and is only ever set by
			// the test that saves one, so an empty path here just means no such file was written this run.
			if (!AssetFilename.IsEmpty())
			{
				IFileManager::Get().Delete(*AssetFilename, false, true, true);
				AssetFilename.Empty();
			}
		});

		It("KeepsAnInlinedPackedMeshAcrossAMapSaveAndReload", [this]()
		{
			verse::entity* PackedMeshEntity = MakeInlinedPackedMeshEntity(3);
			if (!TestNotNull(TEXT("Packed mesh entity with an inlined packed mesh"), PackedMeshEntity))
			{
				return;
			}
			TestEqual(TEXT("Authored packed mesh entity owns one packed mesh"), CountInlinedPackedMeshes(PackedMeshEntity), 1);
			verse::mesh_component* MeshComponent = PackedMeshEntity->GetComponentByType<verse::mesh_component>();
			if (!TestNotNull(TEXT("Authored mesh component"), MeshComponent))
			{
				return;
			}
			TestResolvesWithoutASoftPath(MeshComponent, Cast<UPackedMesh>(MeshComponent->GetUEAsset()));

			if (!TestTrue(TEXT("Map saved"), SaveWorld()))
			{
				return;
			}
			const ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(PackedMeshEntity->GetParentNative());
			TestFalse(TEXT("Level entity actor holding a persistent entity is saved with the map"), LevelEntityActor == nullptr || LevelEntityActor->HasAnyFlags(RF_Transient));
			if (!TestTrue(TEXT("Authored world unloaded"), UnloadAuthoredWorld()))
			{
				return;
			}

			ReloadedPackage = LoadPackage(nullptr, *Filename, LOAD_None);
			if (!TestNotNull(TEXT("Map reloaded"), ReloadedPackage))
			{
				return;
			}
			UWorld* ReloadedWorld = UWorld::FindWorldInPackage(ReloadedPackage);
			if (!TestNotNull(TEXT("Reloaded world"), ReloadedWorld))
			{
				return;
			}
			const ULevel* ReloadedLevel = ReloadedWorld->PersistentLevel;
			ALevelEntity* ReloadedLevelEntityActor = ALevelEntity::GetLevelEntityActor(ReloadedLevel);
			if (!TestNotNull(TEXT("Reloaded level entity actor"), ReloadedLevelEntityActor))
			{
				return;
			}
			verse::entity* ReloadedEntity = FindPackedMeshEntity(ReloadedLevelEntityActor->GetLevelEntity());
			if (!TestNotNull(TEXT("Reloaded packed mesh entity"), ReloadedEntity))
			{
				return;
			}

			// Nothing has resolved the wrapper yet, so only its serialized hard reference can keep the packed mesh alive here.
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

			TestEqual(TEXT("Reloaded packed mesh entity still owns its inlined packed mesh"), CountInlinedPackedMeshes(ReloadedEntity), 1);

			verse::mesh_component* ReloadedMeshComponent = ReloadedEntity->GetComponentByType<verse::mesh_component>();
			if (!TestNotNull(TEXT("Reloaded mesh component"), ReloadedMeshComponent))
			{
				return;
			}
			UPackedMesh* ReloadedPackedMesh = Cast<UPackedMesh>(ReloadedMeshComponent->GetUEAsset());
			if (!TestNotNull(TEXT("Reloaded mesh component resolves its packed mesh"), ReloadedPackedMesh))
			{
				return;
			}
			TestTrue(TEXT("Resolved packed mesh is the one inlined in the reloaded packed mesh entity"), ReloadedPackedMesh->IsIn(ReloadedEntity));
			TestEqual(TEXT("Resolved packed mesh kept its instances"), ReloadedPackedMesh->GetNumInstances(), 3);
			TestResolvesWithoutASoftPath(ReloadedMeshComponent, ReloadedPackedMesh);
		});

		It("KeepsResolvingAnInlinedPackedMeshWhoseEntityWasRenamedBeforeTheSave", [this]()
		{
			verse::entity* PackedMeshEntity = MakeInlinedPackedMeshEntity(3);
			if (!TestNotNull(TEXT("Packed mesh entity with an inlined packed mesh"), PackedMeshEntity))
			{
				return;
			}
			// A paste renames the entity tree after the wrapper was bound, which moves the inlined packed mesh with it.
			if (!TestTrue(TEXT("Packed mesh entity renamed"), PackedMeshEntity->Rename(TEXT("PackedMeshEntityRenamed"), nullptr, REN_DontCreateRedirectors | REN_NonTransactional)))
			{
				return;
			}

			if (!TestTrue(TEXT("Map saved"), SaveWorld()))
			{
				return;
			}
			if (!TestTrue(TEXT("Authored world unloaded"), UnloadAuthoredWorld()))
			{
				return;
			}

			ReloadedPackage = LoadPackage(nullptr, *Filename, LOAD_None);
			if (!TestNotNull(TEXT("Map reloaded"), ReloadedPackage))
			{
				return;
			}
			UWorld* ReloadedWorld = UWorld::FindWorldInPackage(ReloadedPackage);
			if (!TestNotNull(TEXT("Reloaded world"), ReloadedWorld))
			{
				return;
			}
			ALevelEntity* ReloadedLevelEntityActor = ALevelEntity::GetLevelEntityActor(ReloadedWorld->PersistentLevel);
			if (!TestNotNull(TEXT("Reloaded level entity actor"), ReloadedLevelEntityActor))
			{
				return;
			}
			verse::entity* ReloadedEntity = FindPackedMeshEntity(ReloadedLevelEntityActor->GetLevelEntity());
			if (!TestNotNull(TEXT("Reloaded packed mesh entity"), ReloadedEntity))
			{
				return;
			}
			verse::mesh_component* ReloadedMeshComponent = ReloadedEntity->GetComponentByType<verse::mesh_component>();
			if (!TestNotNull(TEXT("Reloaded mesh component"), ReloadedMeshComponent))
			{
				return;
			}
			UPackedMesh* ReloadedPackedMesh = Cast<UPackedMesh>(ReloadedMeshComponent->GetUEAsset());
			if (!TestNotNull(TEXT("Reloaded mesh component resolves its packed mesh"), ReloadedPackedMesh))
			{
				return;
			}
			TestTrue(TEXT("Resolved packed mesh is the one inlined in the renamed packed mesh entity"), ReloadedPackedMesh->IsIn(ReloadedEntity));
			TestResolvesWithoutASoftPath(ReloadedMeshComponent, ReloadedPackedMesh);
		});

		It("KeepsTheAssetPathOfAStandalonePackedMeshAcrossAMapSaveAndReload", [this]()
		{
			UPackedMesh* PackedMesh = MakeStandalonePackedMesh();
			if (!TestNotNull(TEXT("Standalone packed mesh"), PackedMesh))
			{
				return;
			}
			verse::entity* PackedMeshEntity = ConstructPackedMeshEntity();
			verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(PackedMeshEntity, NAME_None, RF_Transactional);
			verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(MeshComponent, NAME_None, RF_Transactional);
			Wrapper->SetAssetPath(PackedMesh->GetPathName());
			// A path picked in the details panel is recorded as overridden by the property edit; set by code, it records itself.
			FOverridableManager::Get().OverrideAllObjectProperties(Wrapper);
			MeshComponent->Mesh.Init(Wrapper, MeshComponent);
			UE::SceneGraphAPI::AddComponent(PackedMeshEntity, MeshComponent);
			if (!TestTrue(TEXT("Mesh component resolves the standalone packed mesh before the save"), MeshComponent->GetUEAsset() == PackedMesh))
			{
				return;
			}

			if (!TestTrue(TEXT("Map saved"), SaveWorld()))
			{
				return;
			}
			if (!TestTrue(TEXT("Authored world unloaded"), UnloadAuthoredWorld()))
			{
				return;
			}
			ReloadedPackage = LoadPackage(nullptr, *Filename, LOAD_None);
			if (!TestNotNull(TEXT("Map reloaded"), ReloadedPackage))
			{
				return;
			}
			UWorld* ReloadedWorld = UWorld::FindWorldInPackage(ReloadedPackage);
			if (!TestNotNull(TEXT("Reloaded world"), ReloadedWorld))
			{
				return;
			}
			ALevelEntity* ReloadedLevelEntityActor = ALevelEntity::GetLevelEntityActor(ReloadedWorld->PersistentLevel);
			if (!TestNotNull(TEXT("Reloaded level entity actor"), ReloadedLevelEntityActor))
			{
				return;
			}
			verse::entity* ReloadedEntity = FindPackedMeshEntity(ReloadedLevelEntityActor->GetLevelEntity());
			if (!TestNotNull(TEXT("Reloaded packed mesh entity"), ReloadedEntity))
			{
				return;
			}
			verse::mesh_component* ReloadedMeshComponent = ReloadedEntity->GetComponentByType<verse::mesh_component>();
			if (!TestNotNull(TEXT("Reloaded mesh component"), ReloadedMeshComponent))
			{
				return;
			}
			verse::packed_mesh* ReloadedWrapper = Cast<verse::packed_mesh>(ReloadedMeshComponent->Mesh.Get().Get());
			if (!TestNotNull(TEXT("Reloaded packed_mesh wrapper"), ReloadedWrapper))
			{
				return;
			}
			TestNull(TEXT("Reloaded wrapper holds no inlined packed mesh"), ReloadedWrapper->GetInlinedPackedMesh());
			TestEqual(TEXT("Reloaded wrapper records the standalone asset path"), ReloadedWrapper->GetSoftObjectPath().ToString(), PackedMesh->GetPathName());
			TestTrue(TEXT("Reloaded mesh component resolves the standalone packed mesh"), ReloadedMeshComponent->GetUEAsset() == PackedMesh);

			// Unlike an inlined packed mesh, a standalone one is an external dependency that streaming must preload.
			TArray<TObjectPtr<UVerseAssetPtr>> ReferencedAssets;
			verse::Assets::CollectReferencedAssets(ReloadedMeshComponent, ReferencedAssets);
			TestTrue(TEXT("The standalone packed mesh is reported as a referenced asset"), ReferencedAssets.Contains(ReloadedWrapper));
		});

		It("DropsAStandaloneAssetPathWhenAnInlinedPackedMeshIsSetAndKeepsItDroppedWhenCleared", [this]()
		{
			UPackedMesh* StandalonePackedMesh = MakeStandalonePackedMesh();
			verse::entity* PackedMeshEntity = ConstructPackedMeshEntity();
			UPackedMesh* InlinedPackedMesh = UE::PackedMeshTests::BuildPackedMesh(PackedMeshEntity, CubeMesh, { FTransform::Identity });
			if (!TestNotNull(TEXT("Standalone packed mesh"), StandalonePackedMesh) || !TestNotNull(TEXT("Inlined packed mesh"), InlinedPackedMesh))
			{
				return;
			}
			verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(PackedMeshEntity, NAME_None, RF_Transactional);
			verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(MeshComponent, NAME_None, RF_Transactional);
			Wrapper->SetAssetPath(StandalonePackedMesh->GetPathName());
			MeshComponent->Mesh.Init(Wrapper, MeshComponent);
			if (!TestTrue(TEXT("Mesh component resolves the standalone packed mesh first"), MeshComponent->GetUEAsset() == StandalonePackedMesh))
			{
				return;
			}

			Wrapper->SetInlinedPackedMesh(InlinedPackedMesh);
			TestResolvesWithoutASoftPath(MeshComponent, InlinedPackedMesh);

			// Clearing the inlined packed mesh must not bring any path back.
			Wrapper->SetInlinedPackedMesh(nullptr);
			TestNull(TEXT("A cleared wrapper resolves nothing"), MeshComponent->GetUEAsset());
			TestTrue(TEXT("A cleared wrapper records no asset path"), Wrapper->GetSoftObjectPath().IsNull());
		});

		It("ClearsARecordedPathOnAnInlinedWrapperOnLoad", [this]()
		{
			// SetAssetPath after SetInlinedPackedMesh puts the wrapper into a state SetInlinedPackedMesh itself never produces
			// on its own: an inlined packed mesh and a recorded path at once. PostLoad must heal that back to a path-free
			// wrapper, so an inlined packed mesh is always resolved through InlinedPackedMesh alone.
			UPackedMesh* StandalonePackedMesh = MakeStandalonePackedMesh();
			verse::entity* PackedMeshEntity = ConstructPackedMeshEntity();
			UPackedMesh* InlinedPackedMesh = UE::PackedMeshTests::BuildPackedMesh(PackedMeshEntity, CubeMesh, { FTransform::Identity });
			if (!TestNotNull(TEXT("Standalone packed mesh"), StandalonePackedMesh) || !TestNotNull(TEXT("Inlined packed mesh"), InlinedPackedMesh))
			{
				return;
			}
			verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(PackedMeshEntity, NAME_None, RF_Transactional);
			verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(MeshComponent, NAME_None, RF_Transactional);
			Wrapper->SetInlinedPackedMesh(InlinedPackedMesh);
			Wrapper->SetAssetPath(StandalonePackedMesh->GetPathName());
			if (!TestFalse(TEXT("Stale path recorded before PostLoad"), Wrapper->GetSoftObjectPath().IsNull()))
			{
				return;
			}

			Wrapper->PostLoad();
			TestTrue(TEXT("PostLoad clears the stale path"), Wrapper->GetSoftObjectPath().IsNull());
			TestTrue(TEXT("Inlined packed mesh survives PostLoad"), Wrapper->GetInlinedPackedMesh() == InlinedPackedMesh);
			MeshComponent->Mesh.Init(Wrapper, MeshComponent);
			TestTrue(TEXT("Mesh component resolves the inlined packed mesh after the heal"), MeshComponent->GetUEAsset() == InlinedPackedMesh);
		});

		It("DropsTheCachedInlinedPackedMeshWhenAStandaloneStateIsLoadedOverIt", [this]()
		{
			// Load, copies and undo write a serialized state into an existing wrapper, so a cached inlined packed mesh must not
			// outlive the InlinedPackedMesh it was resolved from.
			UPackedMesh* StandalonePackedMesh = MakeStandalonePackedMesh();
			verse::entity* PackedMeshEntity = ConstructPackedMeshEntity();
			UPackedMesh* InlinedPackedMesh = UE::PackedMeshTests::BuildPackedMesh(PackedMeshEntity, CubeMesh, { FTransform::Identity });
			if (!TestNotNull(TEXT("Standalone packed mesh"), StandalonePackedMesh) || !TestNotNull(TEXT("Inlined packed mesh"), InlinedPackedMesh))
			{
				return;
			}
			verse::packed_mesh* StandaloneWrapper = NewObject<verse::packed_mesh>(GetTransientPackage(), NAME_None, RF_Transient);
			StandaloneWrapper->SetAssetPath(StandalonePackedMesh->GetPathName());
			// Copied as a load reads it: a persistent archive leaves the transient cached object behind, so the wrapper keeps its own
			// cached inlined packed mesh through the copy and only the loaded state can drop it.
			TArray<uint8> StandaloneState;
			{
				FObjectWriter Writer(StandaloneState);
				Writer.SetIsPersistent(true);
				StandaloneWrapper->Serialize(Writer);
			}

			verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(PackedMeshEntity, NAME_None, RF_Transient);
			Wrapper->SetInlinedPackedMesh(InlinedPackedMesh);
			if (!TestTrue(TEXT("Wrapper caches the inlined packed mesh first"), Wrapper->Get(/*bLoadIfNotFound=*/false) == InlinedPackedMesh))
			{
				return;
			}

			{
				FObjectReader Reader(StandaloneState);
				Reader.SetIsPersistent(true);
				Wrapper->Serialize(Reader);
			}
			TestNull(TEXT("The loaded state holds no inlined packed mesh"), Wrapper->GetInlinedPackedMesh());
			TestTrue(TEXT("The loaded state records the standalone path"), Wrapper->GetSoftObjectPath() == FSoftObjectPath(StandalonePackedMesh));
			TestTrue(TEXT("The previous inlined packed mesh is no longer cached"), Wrapper->Get(/*bLoadIfNotFound=*/false) != InlinedPackedMesh);
			TestTrue(TEXT("The wrapper resolves the standalone packed mesh"), Wrapper->Get(/*bLoadIfNotFound=*/true) == StandalonePackedMesh);
		});

		It("DropsACachedStandalonePackedMeshWhenAnInlinedStateIsLoadedOverIt", [this]()
		{
			// An inlined packed mesh is resolved through InlinedPackedMesh alone, so a cached standalone packed mesh must not
			// outlive a load of an inlined state, even one that still records the standalone path until PostLoad clears it.
			UPackedMesh* StandalonePackedMesh = MakeStandalonePackedMesh();
			verse::entity* PackedMeshEntity = ConstructPackedMeshEntity();
			UPackedMesh* InlinedPackedMesh = UE::PackedMeshTests::BuildPackedMesh(PackedMeshEntity, CubeMesh, { FTransform::Identity });
			if (!TestNotNull(TEXT("Standalone packed mesh"), StandalonePackedMesh) || !TestNotNull(TEXT("Inlined packed mesh"), InlinedPackedMesh))
			{
				return;
			}
			verse::packed_mesh* InlinedWrapper = NewObject<verse::packed_mesh>(PackedMeshEntity, NAME_None, RF_Transient);
			InlinedWrapper->SetInlinedPackedMesh(InlinedPackedMesh);
			InlinedWrapper->SetAssetPath(StandalonePackedMesh->GetPathName());
			// Copied as a load reads it, so the wrapper's own cached standalone packed mesh survives the copy and only the loaded state
			// can drop it.
			TArray<uint8> InlinedState;
			{
				FObjectWriter Writer(InlinedState);
				Writer.SetIsPersistent(true);
				InlinedWrapper->Serialize(Writer);
			}

			verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(GetTransientPackage(), NAME_None, RF_Transient);
			Wrapper->SetAssetPath(StandalonePackedMesh->GetPathName());
			if (!TestTrue(TEXT("Wrapper caches the standalone packed mesh first"), Wrapper->Get(/*bLoadIfNotFound=*/true) == StandalonePackedMesh))
			{
				return;
			}

			{
				FObjectReader Reader(InlinedState);
				Reader.SetIsPersistent(true);
				Wrapper->Serialize(Reader);
			}
			TestTrue(TEXT("The loaded state holds the inlined packed mesh"), Wrapper->GetInlinedPackedMesh() == InlinedPackedMesh);
			TestTrue(TEXT("The standalone packed mesh is no longer cached"), Wrapper->Get(/*bLoadIfNotFound=*/false) != StandalonePackedMesh);
			TestTrue(TEXT("The wrapper resolves the inlined packed mesh"), Wrapper->Get(/*bLoadIfNotFound=*/true) == InlinedPackedMesh);
		});

		// InlinedPackedMesh is carried by Serialize alone, not by property copy, so a wrapper created from an archetype starts
		// without the packed mesh its archetype holds; nothing produces such a wrapper yet, and the warning marks the gap.
		It("WarnsWhenAWrapperIsCreatedFromAnArchetypeHoldingAnInlinedPackedMesh", [this]()
		{
			verse::packed_mesh* Archetype = NewObject<verse::packed_mesh>(GetTransientPackage(), NAME_None, RF_Transient);
			TArray<FTransform> Transforms;
			Transforms.Add(FTransform::Identity);
			UPackedMesh* PackedMesh = UE::PackedMeshTests::BuildPackedMesh(Archetype, CubeMesh, Transforms);
			if (!TestNotNull(TEXT("Packed mesh built"), PackedMesh))
			{
				return;
			}
			Archetype->SetInlinedPackedMesh(PackedMesh);

			verse::packed_mesh* Instance = NewObject<verse::packed_mesh>(GetTransientPackage(), NAME_None, RF_Transient);
			FEditorCacheArchetypeManager::Get().CacheArchetype(Instance, Archetype);
			ON_SCOPE_EXIT
			{
				FEditorCacheArchetypeManager::Get().ResetCacheArchetype(Instance);
			};
			if (!TestTrue(TEXT("The instance is built from the archetype"), Instance->GetArchetype() == Archetype))
			{
				return;
			}
			TestNull(TEXT("The instance does not carry its archetype's inlined packed mesh"), Instance->GetInlinedPackedMesh());

			// The wrapper has nothing to load, which is where the missing packed mesh is noticed.
			AddExpectedMessage(TEXT("archetype holds an inlined packed mesh"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			Instance->AsyncLoad();
		});

		It("DoesNotWarnForAWrapperCreatedFromItsClassDefaults", [this]()
		{
			verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(GetTransientPackage(), NAME_None, RF_Transient);
			TestNull(TEXT("A plain wrapper holds no inlined packed mesh"), Wrapper->GetInlinedPackedMesh());

			// Loading is where the warning is raised, so both paths run, as they would for a wrapper with nothing to load.
			const UE::PackedMeshTests::FScopedLogFragmentCounter Counter(TEXT("archetype holds an inlined packed mesh"));
			Wrapper->AsyncLoad();
			Wrapper->Get(/*bLoadIfNotFound=*/true);
			TestEqual(TEXT("Loading a wrapper whose archetype is its class defaults does not warn"), Counter.GetCount(), 0);
		});

		It("CompletesAnAsyncLoadOfAnInlinedPackedMesh", [this]()
		{
			verse::entity* PackedMeshEntity = MakeInlinedPackedMeshEntity(1);
			if (!TestNotNull(TEXT("Packed mesh entity with an inlined packed mesh"), PackedMeshEntity))
			{
				return;
			}
			verse::mesh_component* MeshComponent = PackedMeshEntity->GetComponentByType<verse::mesh_component>();
			if (!TestNotNull(TEXT("Mesh component"), MeshComponent))
			{
				return;
			}
			verse::packed_mesh* Wrapper = Cast<verse::packed_mesh>(MeshComponent->Mesh.Get().Get());
			if (!TestNotNull(TEXT("packed_mesh wrapper"), Wrapper))
			{
				return;
			}
			UPackedMesh* PackedMesh = Wrapper->GetInlinedPackedMesh();

			// The completion delegate normally lands a frame later even for an asset already in memory; running it
			// inline here lets WaitUntilComplete cover the delegate too, not just the handle's own completion flag.
			IConsoleVariable* DelayFramesCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
			const int32 OriginalDelayFrames = DelayFramesCVar ? DelayFramesCVar->GetInt() : 0;
			const EConsoleVariableFlags OriginalDelayFramesSetBy = DelayFramesCVar ? static_cast<EConsoleVariableFlags>(DelayFramesCVar->GetFlags() & ECVF_SetByMask) : ECVF_SetByConstructor;
			if (DelayFramesCVar)
			{
				DelayFramesCVar->Set(0, ECVF_SetByCode);
			}
			ON_SCOPE_EXIT
			{
				// Setting the previous value back would leave the variable at code priority, above any later ini or
				// scalability value, for the rest of the session. Unsetting the code tier lets value and priority fall
				// back through the variable's history instead; that tier holds a single value, so the one it had before
				// is put back.
				if (DelayFramesCVar)
				{
					DelayFramesCVar->Unset(ECVF_SetByCode);
					if (OriginalDelayFramesSetBy == ECVF_SetByCode)
					{
						DelayFramesCVar->Set(OriginalDelayFrames, ECVF_SetByCode);
					}
				}
			};

			// Counted through a shared counter rather than a stack variable: if a higher-priority tier keeps the cvar
			// above 0, the delegate fires on a later frame, after this lambda and its stack have already returned.
			const TSharedRef<int32> DelegateCallCount = MakeShared<int32>(0);
			const TSharedPtr<FStreamableHandle> Handle = Wrapper->AsyncLoad(FStreamableDelegate::CreateLambda([DelegateCallCount]()
			{
				++*DelegateCallCount;
			}));
			if (TestTrue(TEXT("Async load returns a handle"), Handle.IsValid()))
			{
				// Bounded, so a load that never completes fails the test instead of stalling the whole run.
				const EAsyncPackageState::Type WaitResult = Handle->WaitUntilComplete(10.0f);
				if (!TestTrue(TEXT("Async load completed within 10 seconds"), WaitResult == EAsyncPackageState::Complete && Handle->HasLoadCompleted()))
				{
					return;
				}
				TestTrue(TEXT("Async load loaded the inlined packed mesh"), Handle->GetLoadedAsset() == PackedMesh);
				TestTrue(TEXT("Wrapper resolved the inlined packed mesh"), Wrapper->Get(/*bLoadIfNotFound=*/false) == PackedMesh);
				TestEqual(TEXT("Completion delegate fired exactly once"), *DelegateCallCount, 1);
			}
		});

		It("KeepsABatchsPawnIgnoringCollisionResponseAcrossAnAssetSaveAndReload", [this]()
		{
			const FString AssetPackageName = FString::Printf(TEXT("/Temp/PackedMeshPersistence/CollisionAsset_%s"), *FGuid::NewGuid().ToString());
			AssetFilename = FPackageName::LongPackageNameToFilename(AssetPackageName, TEXT(".uasset"));
			IFileManager::Get().Delete(*AssetFilename, false, true, true);

			AssetPackage = CreatePackage(*AssetPackageName);
			AssetPackage->MarkAsFullyLoaded();

			FPackedMeshBuildInput Input;
			FPackedMeshBuildInput::FInstance& Instance = Input.Instances.AddDefaulted_GetRef();
			Instance.Mesh = CubeMesh;
			Instance.Transform = FTransform::Identity;
			// A named profile alone would survive a reload through LoadProfileData; the explicit per-channel
			// override below is what invalidates the profile name and forces the transient response container
			// to be rebuilt from the serialized array, which is the path PostLoadFixup covers.
			FSoftISMComponentDescriptor Descriptor;
			Descriptor.bUseDefaultCollision = false;
			Descriptor.BodyInstance.SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			Descriptor.BodyInstance.SetResponseToChannel(ECC_Pawn, ECR_Ignore);
			Instance.DescriptorIndex = Input.AddDescriptor(Descriptor);
			UPackedMesh* PackedMesh = FPackedMeshBuilder::Build(Input, AssetPackage, TEXT("CollisionAsset"));
			if (!TestNotNull(TEXT("Packed mesh built"), PackedMesh))
			{
				return;
			}

			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Standalone;
			SaveArgs.bSlowTask = false;
			SaveArgs.bWarnOfLongFilename = false;
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(AssetFilename), true);
			if (!TestTrue(TEXT("Packed mesh asset saved"), UPackage::Save(AssetPackage, PackedMesh, *AssetFilename, SaveArgs).IsSuccessful()))
			{
				return;
			}

			PackedMesh = nullptr;
			FText ErrorMessage;
			if (!TestTrue(TEXT("Authored asset package unloaded"), UPackageTools::UnloadPackages({ AssetPackage }, ErrorMessage, /*bUnloadDirtyPackages*/ true)))
			{
				return;
			}
			AssetPackage = nullptr;
			// Nothing else references the authored packed mesh, so a genuine reload (not the still-resident object) is exercised below.
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			if (!TestNull(TEXT("Authored asset package fully unloaded"), FindPackage(nullptr, *AssetPackageName)))
			{
				return;
			}

			ReloadedPackage = LoadPackage(nullptr, *AssetFilename, LOAD_None);
			if (!TestNotNull(TEXT("Asset reloaded"), ReloadedPackage))
			{
				return;
			}
			UPackedMesh* ReloadedPackedMesh = FindObject<UPackedMesh>(ReloadedPackage, TEXT("CollisionAsset"));
			if (!TestNotNull(TEXT("Reloaded packed mesh resolves"), ReloadedPackedMesh))
			{
				return;
			}

			UE::PackedMeshTests::FPackedMeshEntity Subject = UE::PackedMeshTests::MakePackedMeshEntity(*World, ReloadedPackedMesh);
			if (Subject.MeshComponent == nullptr)
			{
				return;
			}
			UE::PackedMeshTests::AddToScene(Subject, *World);
			UE::PackedMeshTests::TickWorld(*World, 2);

			FHitResult BlockingHit;
			TestTrue(TEXT("Reloaded body still blocks the default channel, proving the body genuinely exists"), SweepAtOriginOnChannel(ECC_WorldStatic, BlockingHit));

			FHitResult PawnHit;
			TestFalse(TEXT("Reloaded body still ignores Pawn"), SweepAtOriginOnChannel(ECC_Pawn, PawnHit));

			UE::PackedMeshTests::Shutdown(Subject, *World);
		});
	}
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
