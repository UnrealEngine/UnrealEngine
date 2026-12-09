// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// ====================================================================================================================================================================================================
// Packed mesh editor - Test Suite (SceneGraph.PackedMesh.Editor)
//
// Editor integration: registration, ignore ids, entity duplicate/paste, Verse reflection.
// Duplicate tests use a packed mesh entity with an inlined packed mesh in an editor world.
//
// Tests (14):
// +-------+------------------------------------------------------------------------------------------------+----------------------------------------------------------+--------+---------------------+
// | Group | Test                                                                                           | What it verifies                                         | World  | Packed mesh         |
// +-------+------------------------------------------------------------------------------------------------+----------------------------------------------------------+--------+---------------------+
// | 1     | AssetComponentRegistration.RegistersThePackedMeshAsAnAssetComponentAssetClass                  | UPackedMesh class and path -> registered asset class     | Editor | N/A                 |
// | 1     | AssetComponentRegistration.ReadsTheAssetPathBackFromAComponentReferencingAStandalonePackedMesh | Wrapper with asset path -> path read back from component | Editor | Builder, standalone |
// | 1     | AssetComponentRegistration.FindsTheComponentClassOfADroppedStandalonePackedMesh                | Borrowed cube class names the pack -> lookup finds it    | Editor | Builder, standalone |
// +-------+------------------------------------------------------------------------------------------------+----------------------------------------------------------+--------+---------------------+
// | 2     | PrimitiveIdsToIgnore.ReturnsEveryBatchPrimitiveIdForAPackedMeshEntity                          | 2-batch entity -> ignore ids cover every batch primitive | Editor | Builder, transient  |
// +-------+------------------------------------------------------------------------------------------------+----------------------------------------------------------+--------+---------------------+
// | 3     | EntityDuplicate.GivesTheCopyItsOwnInlinedPackedMeshWithEveryInstance                           | Duplicate entity -> own inlined copy, instances, bodies  | Editor | Builder, inlined    |
// | 3     | EntityDuplicate.ClearsThePastedReferenceWhenTheInlinedPackedMeshIsNotInThePastedEntity         | Paste with missing inlined ref -> reference cleared      | Editor | Builder, inlined    |
// | 3     | EntityDuplicate.KeepsThePastedCopyWithItsOwnPackedMeshAcrossAMapSaveAndReload                  | Duplicate, save, reload map -> copy and source keep own  | Editor | Builder, inlined    |
// +-------+------------------------------------------------------------------------------------------------+----------------------------------------------------------+--------+---------------------+
// | 4     | AssetDefinition.IsRegisteredForUPackedMesh                                                     | Asset definition registry -> display name Packed Mesh    | Editor | N/A                 |
// +-------+------------------------------------------------------------------------------------------------+----------------------------------------------------------+--------+---------------------+
// | 5     | Reflector.EmitsAMeshTypedOverrideAndNeverNamesTheInternalType                                  | Override declaration -> typed mesh, never packed_mesh    | Editor | N/A                 |
// | 5     | Reflector.ReflectsForAProjectWithoutInternalAccessOnlyThroughTheAssetsPackedMeshConfigEntry    | Config, internal, SceneGraph, version combos -> defs     | Editor | N/A                 |
// | 5     | Reflector.AliasesARedirectorOnlyWhilePackedMeshReflectionIsEnabled                             | Redirector query, reflection CVar on/off -> 1/0 alias    | Editor | N/A                 |
// | 5     | Reflector.ParsesTheUniqueMaterialsTagIntoSlotNamesAndPaths                                     | Unique materials tag string -> 2 slot names and paths    | Editor | N/A                 |
// | 5     | Reflector.FoldsItsConsoleVariablesIntoTheReflectionConfigHash                                  | Toggle each reflection CVar -> config hash changes       | Editor | N/A                 |
// | 5     | Reflector.FiltersTheNamedGuardSlotsWhileSubstitutingADefaultMaterialForTheNullPathSlot         | None/Mesh slots dropped, Mesh reported, null path kept   | Editor | N/A                 |
// +-------+------------------------------------------------------------------------------------------------+----------------------------------------------------------+--------+---------------------+
//
// ====================================================================================================================================================================================================

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "AssetDefinition.h"
#include "AssetDefinitionRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetDataTagMap.h"
#include "Assets/AssetTypes.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/AssetComponentHelpers.h"
#include "Components/ComponentInterfaces.h"
#include "CoreGlobals.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Level.h"
#include "Engine/OverlapResult.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityTypedElementInterfaces.h"
#include "EntityTypedElementSupport.h"
#include "ExecutionManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "LevelEntity.h"
#include "PackedMesh.h"
#include "PackedMeshBuilder.h"
#include "PackedMeshReflection.h"
#include "MeshEntityComponent.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringOutputDevice.h"
#include "ObjectTools.h"
#include "PackageTools.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsBodyInstanceOwnerInterface.h"
#include "PrimitiveSceneProxy.h"
#include "TransformEntityComponent.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UnrealType.h"
#include "VerseAssetReflection.h"
#include "VerseAssetsConfig.h"
#include "VerseIndent.h"
#include "VersePackedMesh.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseNativeTypeDesc.h"
#include "uLang/Common/Containers/Set.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"

#define LOCTEXT_NAMESPACE "PackedMeshEditorTests"

namespace FPackedMeshEditorTests
{
#if WITH_VERSE_COMPILER
	/**
	 * Test-only forwarder that exposes the protected property-generation loop so its guard behavior can be
	 * asserted end to end, without adding new public API to PackedMeshInstancedReflection itself.
	 */
	class FGuardProbeReflection final : public verse::MeshReflection::PackedMeshInstancedReflection
	{
	public:
		explicit FGuardProbeReflection(const FString& AssetTypeName)
			: PackedMeshInstancedReflection(AssetTypeName)
		{
		}

		bool ProbeGetVersePropertiesFromObjectProperties(const verse::IPropertyReflection::FPropertyGeneratorInput& Input, verse::IPropertyReflection::FPropertyGeneratorOutput& Output) const
		{
			return GetVersePropertiesFromObjectProperties(Input, Output);
		}
	};
#endif // WITH_VERSE_COMPILER

	BEGIN_DEFINE_SPEC(FPackedMeshEditorSpec, "SceneGraph.PackedMesh.Editor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		UWorld* World = nullptr;
		TArray<TObjectPtr<UObject>> AssetsToDelete;

		/** The test context's world lives in a transient package, so the specs that save a map use this one instead. */
		UWorld* MapWorld = nullptr;
		UPackage* MapPackage = nullptr;
		FString MapFilename;
		UPackage* ReloadedMapPackage = nullptr;

		/**
		 * Makes a world in its own /Temp package the one the helpers here work in. It is named after its package, as a saved
		 * map is: a world named otherwise is renamed on load, which moves every object away from the paths recorded before
		 * the save.
		 */
		void UseNewMapWorld()
		{
			const FString PackageName = FString::Printf(TEXT("/Temp/PackedMeshEditorTests/Map_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			MapFilename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetMapPackageExtension());
			MapPackage = CreatePackage(*PackageName);
			MapPackage->MarkAsFullyLoaded();
			MapWorld = UWorld::CreateWorld(EWorldType::Editor, false, FName(*FPackageName::GetShortName(PackageName)), MapPackage, /*bAddToRoot*/ false);
			// A new map gets these flags from the editor; a map save harvests from RF_Standalone roots.
			MapWorld->SetFlags(RF_Public | RF_Standalone);
			// World::Tick asserts without a registered world context; a bare CreateWorld does not add one.
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(MapWorld->WorldType);
			WorldContext.SetCurrentWorld(MapWorld);
			World = MapWorld;
		}

		/** Saves the map world with the root selection FEditorFileUtils::SaveWorld uses. */
		bool SaveMapWorld()
		{
			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Standalone;
			SaveArgs.bSlowTask = false;
			SaveArgs.bWarnOfLongFilename = false;
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(MapFilename), true);
			return UPackage::Save(MapPackage, MapWorld, *MapFilename, SaveArgs).IsSuccessful();
		}

		/** Tears the map world down completely so a reload cannot be satisfied by objects that never left memory. */
		bool UnloadMapWorld()
		{
			World = TestContext->TestWorld;
			MapWorld->DestroyWorld(false);
			GEngine->DestroyWorldContext(MapWorld);
			MapWorld->MarkAsGarbage();
			MapWorld = nullptr;

			const FString PackageName = MapPackage->GetName();
			FText ErrorMessage;
			const bool bUnloaded = UPackageTools::UnloadPackages({ MapPackage }, ErrorMessage, /*bUnloadDirtyPackages*/ true);
			MapPackage = nullptr;
			return bUnloaded && FindPackage(nullptr, *PackageName) == nullptr;
		}

		/**
		 * An inlined packed mesh is a subobject of its entity, not an asset, so its wrapper carries no soft path: the path
		 * would name a subobject of the entity's own package, which generic asset walks either ensure on
		 * (verse::Assets::CollectReferencedAssets, feeding Entity Streaming) or report as a self-dependency.
		 */
		static bool CarriesNoSoftPath(verse::mesh_component& MeshComponent)
		{
			verse::packed_mesh* Wrapper = Cast<verse::packed_mesh>(MeshComponent.Mesh.Get().Get());
			if (Wrapper == nullptr || !Wrapper->GetSoftObjectPath().IsNull() || !Wrapper->GetSoftObjectPtr().IsNull())
			{
				return false;
			}
			// CollectReferencedAssets only adds a wrapper whose soft path is non-null; an inlined packed mesh's null path
			// means it is never considered in the first place, so the walk collecting nothing is the expected outcome.
			TArray<TObjectPtr<UVerseAssetPtr>> ReferencedAssets;
			verse::Assets::CollectReferencedAssets(&MeshComponent, ReferencedAssets);
			return ReferencedAssets.IsEmpty();
		}

		/** A standalone packed mesh of two cubes in its own /Temp package, as prefab conversion would produce; AfterEach unloads it through ForceDeleteObjects on AssetsToDelete rather than through RF_Transient. */
		UPackedMesh* MakeStandalonePackedMesh()
		{
			const FString Name = FString::Printf(TEXT("PackedMeshEditorTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			UPackage* Package = CreatePackage(*(TEXT("/Temp/PackedMeshEditorTests/") + Name));
			FPackedMeshBuildInput Input;
			for (int32 Index = 0; Index < 2; ++Index)
			{
				FPackedMeshBuildInput::FInstance& Instance = Input.Instances.AddDefaulted_GetRef();
				Instance.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				Instance.Transform = FTransform(FQuat::Identity, FVector(200.0 * Index, 0.0, 0.0));
			}
			UPackedMesh* PackedMesh = FPackedMeshBuilder::Build(Input, Package, FName(*Name));
			if (PackedMesh != nullptr)
			{
				AssetsToDelete.Add(PackedMesh);
			}
			return PackedMesh;
		}

		/**
		 * Same shape as the PCG node's output: a packed mesh entity under the level entity, a packed mesh inlined in it and a
		 * mesh_component whose packed_mesh wrapper holds that packed mesh. The cube batch round-trips through FTransform3f
		 * and the far sphere batch does not, so both transform storages are populated; every instance carries custom data,
		 * and the cube descriptor overrides one collision channel, which lives in a transient container rebuilt on load.
		 */
		verse::entity* MakeInlinedPackedMeshEntity()
		{
			ALevelEntity* LevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel);
			verse::entity* PackedMeshEntity = UE::SceneGraphAPI::ConstructEntity(LevelEntityActor->GetLevelEntity(), verse::entity::StaticClass(), FName("PackedMeshEntity"));
			const FTransform EntityLocalTransform = FTransform::Identity;
			UE::SceneGraphAPI::AddTransformComponent(PackedMeshEntity, &EntityLocalTransform);
			LevelEntityActor->AddEntity(PackedMeshEntity);

			FPackedMeshBuildInput Input;
			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			// Every cube instance shares this same collision setup, so the descriptor is added once and
			// referenced by index rather than copied into each instance below.
			FSoftISMComponentDescriptor CubeDescriptor;
			CubeDescriptor.bUseDefaultCollision = false;
			CubeDescriptor.BodyInstance.SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			CubeDescriptor.BodyInstance.SetResponseToChannel(ECC_Pawn, ECR_Ignore);
			const int32 CubeDescriptorIndex = Input.AddDescriptor(CubeDescriptor);
			for (int32 Index = 0; Index < 3; ++Index)
			{
				FPackedMeshBuildInput::FInstance& Instance = Input.Instances.AddDefaulted_GetRef();
				Instance.Mesh = Cube;
				Instance.Transform = FTransform(FQuat::Identity, FVector(200.0 * Index, 0.0, 0.0));
				Instance.CustomData = { static_cast<float>(Index) + 0.25f, static_cast<float>(Index) * 10.0f };
				Instance.DescriptorIndex = CubeDescriptorIndex;
			}
			UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
			for (int32 Index = 0; Index < 2; ++Index)
			{
				// Float spacing is 0.25 cm this far out, so the 0.1 cm offset exceeds the default 0.05 cm position epsilon.
				FPackedMeshBuildInput::FInstance& Instance = Input.Instances.AddDefaulted_GetRef();
				Instance.Mesh = Sphere;
				Instance.Transform = FTransform(FQuat::Identity, FVector(4000000.1 + 300.0 * Index, 0.0, 0.0));
				Instance.CustomData = { static_cast<float>(Index) + 0.5f, static_cast<float>(Index) * -3.0f };
			}
			UPackedMesh* PackedMesh = FPackedMeshBuilder::Build(Input, PackedMeshEntity);
			if (PackedMesh == nullptr)
			{
				return nullptr;
			}

			verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(PackedMeshEntity, NAME_None, RF_Transactional);
			verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(MeshComponent, NAME_None, RF_Transactional);
			Wrapper->SetInlinedPackedMesh(PackedMesh);
			MeshComponent->Mesh.Init(Wrapper, MeshComponent);
			UE::SceneGraphAPI::AddComponent(PackedMeshEntity, MeshComponent);
			return PackedMeshEntity;
		}

		/** Mirrors the EntityTestSuite TickWorld helper, which this module cannot include: tick functions run at most once per GFrameCounter. */
		void TickWorld(int32 NumFrames)
		{
			for (int32 Frame = 0; Frame < NumFrames; ++Frame)
			{
				++GFrameCounter;
				World->Tick(LEVELTICK_All, 0.016f);
				FExecutionManager::Get().Execute();
				World->SendAllEndOfFrameUpdates();
			}
		}

		static int32 CountPrimitivesWithSceneProxy(verse::mesh_component& MeshComponent)
		{
			TArray<IPrimitiveComponent*> Primitives;
			TComponentInterfaceProvider<IPrimitiveComponent>::Provides(&MeshComponent, Primitives);
			int32 Count = 0;
			for (const IPrimitiveComponent* Primitive : Primitives)
			{
				if (Primitive->GetSceneProxy() != nullptr)
				{
					++Count;
				}
			}
			return Count;
		}

		/** Body count of every body owner overlapping a 10 cm sphere at Location, keyed by the owner's source object. */
		TMap<const UObject*, int32> FindBodyOwnersAt(const FVector& Location) const
		{
			TArray<FOverlapResult> Overlaps;
			const FCollisionQueryParams Params(SCENE_QUERY_STAT(PackedMeshEditorTests), /*bInTraceComplex=*/false);
			World->OverlapMultiByChannel(Overlaps, Location, FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(10.f), Params);

			TMap<const UObject*, int32> BodyCountPerOwner;
			for (const FOverlapResult& Overlap : Overlaps)
			{
				if (const IPhysicsBodyInstanceOwner* Owner = IPhysicsBodyInstanceOwner::GetPhysicsBodyInstanceOwnerFromOverlapResult(Overlap, /*bPreferComponent=*/false))
				{
					BodyCountPerOwner.Add(Owner->GetSourceObject(), Owner->GetAllPhysicsObjects().Num());
				}
			}
			return BodyCountPerOwner;
		}

		/** Same instances in the same order, bit for bit: transforms in both storages, custom data and random ids. */
		static bool HaveIdenticalInstances(const FPackedMeshBatch& Actual, const FPackedMeshBatch& Expected)
		{
			if (Actual.TransformPrecision != Expected.TransformPrecision || Actual.CompressedTransforms.Num() != Expected.CompressedTransforms.Num() || Actual.FullTransforms.Num() != Expected.FullTransforms.Num())
			{
				return false;
			}
			for (int32 Index = 0; Index < Expected.CompressedTransforms.Num(); ++Index)
			{
				if (!Actual.CompressedTransforms[Index].Equals(Expected.CompressedTransforms[Index], 0.0f))
				{
					return false;
				}
			}
			for (int32 Index = 0; Index < Expected.FullTransforms.Num(); ++Index)
			{
				if (!Actual.FullTransforms[Index].Equals(Expected.FullTransforms[Index], 0.0))
				{
					return false;
				}
			}
			return Actual.PerInstanceCustomData == Expected.PerInstanceCustomData && Actual.PerInstanceRandomIDs == Expected.PerInstanceRandomIDs;
		}

		/**
		 * Duplicates a packed mesh entity holding an inlined packed mesh through the editor's Duplicate (Ctrl+D) path, which exports the
		 * entity as T3D text and pastes it back, and checks the copy and the source.
		 */
		void DuplicatePackedMeshEntityAndCheckTheCopy()
		{
			verse::entity* SourceEntity = MakeInlinedPackedMeshEntity();
			ENTITY_TEST_NOT_NULL(TEXT("Source packed mesh entity with an inlined packed mesh"), SourceEntity);
			verse::mesh_component* SourceMeshComponent = SourceEntity->GetComponentByType<verse::mesh_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Source mesh component"), SourceMeshComponent);
			verse::packed_mesh* SourceWrapper = Cast<verse::packed_mesh>(SourceMeshComponent->Mesh.Get().Get());
			ENTITY_TEST_NOT_NULL(TEXT("Source packed_mesh wrapper"), SourceWrapper);
			UPackedMesh* SourcePackedMesh = SourceWrapper->GetInlinedPackedMesh();
			ENTITY_TEST_NOT_NULL(TEXT("Source inlined packed mesh"), SourcePackedMesh);
			ENTITY_TEST_EQUAL(TEXT("Source packed mesh has a cube batch and a sphere batch"), SourcePackedMesh->Batches.Num(), 2);
			const int32 CubeBatchIndex = SourcePackedMesh->Batches.IndexOfByPredicate([](const FPackedMeshBatch& Batch)
			{
				return Batch.TransformPrecision == EPackedMeshTransformPrecision::Compressed;
			});
			const int32 SphereBatchIndex = SourcePackedMesh->Batches.IndexOfByPredicate([](const FPackedMeshBatch& Batch)
			{
				return Batch.TransformPrecision == EPackedMeshTransformPrecision::Full;
			});
			ENTITY_TEST_TRUE(TEXT("Source packed mesh populates both transform storages"), CubeBatchIndex != INDEX_NONE && SphereBatchIndex != INDEX_NONE);
			ENTITY_TEST_EQUAL(TEXT("Source cube batch instances"), SourcePackedMesh->Batches[CubeBatchIndex].GetNumInstances(), 3);
			ENTITY_TEST_EQUAL(TEXT("Source sphere batch instances"), SourcePackedMesh->Batches[SphereBatchIndex].GetNumInstances(), 2);
			ENTITY_TEST_EQUAL(TEXT("Source cube batch carries custom data"), SourcePackedMesh->Batches[CubeBatchIndex].PerInstanceCustomData.Num(), 6);

			// The null scene creates no scene proxies, so the primitive counts only hold with a renderer.
			const bool bCanCountSceneProxies = FApp::CanEverRender();

			TickWorld(2);
			if (bCanCountSceneProxies)
			{
				ENTITY_TEST_EQUAL(TEXT("Source draws one primitive per batch"), CountPrimitivesWithSceneProxy(*SourceMeshComponent), 2);
			}

			ENTITY_TEST_TRUE(TEXT("Source wrapper carries no soft path"), CarriesNoSoftPath(*SourceMeshComponent));

			// Snapshot the source so any change made by the copy or the paste shows up.
			const FGuid SourceBuildId = SourcePackedMesh->BuildId;
			const TArray<FPackedMeshBatch> SourceBatches = SourcePackedMesh->Batches;

			UEntityElementWorldInterface* WorldInterface = GetMutableDefault<UEntityElementWorldInterface>();
			const FTypedElementHandle SourceHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(SourceEntity, true);
			ENTITY_TEST_TRUE(TEXT("Typed element handle acquired for the source"), SourceHandle.IsSet());
			ENTITY_TEST_TRUE(TEXT("Source entity can be duplicated"), WorldInterface->CanDuplicateElement(SourceHandle));

			TArray<FTypedElementHandle> NewElements;
			WorldInterface->DuplicateElements(MakeArrayView(&SourceHandle, 1), World, FVector::ZeroVector, NewElements);
			ENTITY_TEST_EQUAL(TEXT("Duplicate pastes one entity"), NewElements.Num(), 1);
			verse::entity* PastedEntity = UE::EntityTypedElementSupport::GetEntity(NewElements[0]);
			ENTITY_TEST_NOT_NULL(TEXT("Pasted entity"), PastedEntity);
			ENTITY_TEST_TRUE(TEXT("Pasted entity is a new entity"), PastedEntity != SourceEntity);
			ENTITY_TEST_TRUE(TEXT("Pasted entity is a sibling of the source"), PastedEntity->GetParentNative() == SourceEntity->GetParentNative());

			verse::mesh_component* PastedMeshComponent = PastedEntity->GetComponentByType<verse::mesh_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Pasted mesh component"), PastedMeshComponent);
			verse::packed_mesh* PastedWrapper = Cast<verse::packed_mesh>(PastedMeshComponent->Mesh.Get().Get());
			ENTITY_TEST_NOT_NULL(TEXT("Pasted packed_mesh wrapper"), PastedWrapper);
			ENTITY_TEST_TRUE(TEXT("Pasted wrapper is a new wrapper"), PastedWrapper != SourceWrapper);

			UPackedMesh* PastedPackedMesh = Cast<UPackedMesh>(PastedMeshComponent->GetUEAsset());
			ENTITY_TEST_NOT_NULL(TEXT("Pasted mesh component resolves a packed mesh"), PastedPackedMesh);
			ENTITY_TEST_TRUE(TEXT("Pasted mesh component resolves its own copy, never the source packed mesh"), PastedPackedMesh != SourcePackedMesh);
			ENTITY_TEST_TRUE(TEXT("Pasted packed mesh is inlined in the pasted entity"), PastedPackedMesh->GetOuter() == PastedEntity);
			ENTITY_TEST_TRUE(TEXT("Pasted wrapper holds the pasted packed mesh"), PastedWrapper->GetInlinedPackedMesh() == PastedPackedMesh);
			ENTITY_TEST_TRUE(TEXT("Pasted wrapper carries no soft path, to the source packed mesh or any other"), CarriesNoSoftPath(*PastedMeshComponent));

			ENTITY_TEST_EQUAL(TEXT("Pasted packed mesh has the source instance count"), PastedPackedMesh->GetNumInstances(), 5);
			ENTITY_TEST_EQUAL(TEXT("Pasted packed mesh has the source batches"), PastedPackedMesh->Batches.Num(), SourceBatches.Num());
			for (int32 BatchIndex = 0; BatchIndex < SourceBatches.Num(); ++BatchIndex)
			{
				ENTITY_TEST_TRUE(TEXT("Pasted batch has the source per-instance data"), HaveIdenticalInstances(PastedPackedMesh->Batches[BatchIndex], SourceBatches[BatchIndex]));
			}
			ENTITY_TEST_TRUE(TEXT("Pasted packed mesh keeps the BuildId of the bake it copies"), PastedPackedMesh->BuildId == SourceBuildId);
			const FBodyInstance& PastedCubeBody = PastedPackedMesh->Batches[CubeBatchIndex].Descriptor.BodyInstance;
			ENTITY_TEST_TRUE(TEXT("Pasted cube batch still blocks the default channel"), PastedCubeBody.GetResponseToChannel(ECC_WorldStatic) == ECR_Block);
			ENTITY_TEST_TRUE(TEXT("Pasted cube batch still ignores Pawn"), PastedCubeBody.GetResponseToChannel(ECC_Pawn) == ECR_Ignore);

			TickWorld(2);
			if (bCanCountSceneProxies)
			{
				ENTITY_TEST_EQUAL(TEXT("Pasted component draws one primitive per batch"), CountPrimitivesWithSceneProxy(*PastedMeshComponent), 2);
			}
			const TMap<const UObject*, int32> BodyOwners = FindBodyOwnersAt(FVector::ZeroVector);
			ENTITY_TEST_EQUAL(TEXT("Pasted component has one body per cube instance"), BodyOwners.FindRef(PastedMeshComponent), 3);
			ENTITY_TEST_EQUAL(TEXT("Source component still has one body per cube instance"), BodyOwners.FindRef(SourceMeshComponent), 3);

			ENTITY_TEST_TRUE(TEXT("Source wrapper still holds the source packed mesh"), SourceWrapper->GetInlinedPackedMesh() == SourcePackedMesh);
			ENTITY_TEST_TRUE(TEXT("Source mesh component still resolves the source packed mesh"), SourceMeshComponent->GetUEAsset() == SourcePackedMesh);
			ENTITY_TEST_TRUE(TEXT("Source packed mesh is still inlined in the source entity"), SourcePackedMesh->GetOuter() == SourceEntity);
			ENTITY_TEST_TRUE(TEXT("Source wrapper still carries no soft path"), CarriesNoSoftPath(*SourceMeshComponent));
			ENTITY_TEST_TRUE(TEXT("Source BuildId is unchanged"), SourcePackedMesh->BuildId == SourceBuildId);
			ENTITY_TEST_EQUAL(TEXT("Source batches are unchanged"), SourcePackedMesh->Batches.Num(), SourceBatches.Num());
			for (int32 BatchIndex = 0; BatchIndex < SourceBatches.Num(); ++BatchIndex)
			{
				ENTITY_TEST_TRUE(TEXT("Source batch per-instance data is unchanged"), HaveIdenticalInstances(SourcePackedMesh->Batches[BatchIndex], SourceBatches[BatchIndex]));
			}
			if (bCanCountSceneProxies)
			{
				ENTITY_TEST_EQUAL(TEXT("Source still draws one primitive per batch"), CountPrimitivesWithSceneProxy(*SourceMeshComponent), 2);
			}
		}
	END_DEFINE_SPEC(FPackedMeshEditorSpec)

	void FPackedMeshEditorSpec::Define()
	{
		BeforeEach([this]()
		{
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			World = TestContext->TestWorld;
		});

		AfterEach([this]()
		{
			// Delete the standalone assets before resetting the test context: the context's destructor
			// runs CollectGarbage, which would otherwise reclaim these GC-visible pointers first.
			TArray<UObject*> ObjectsToDelete;
			ObjectsToDelete.Reserve(AssetsToDelete.Num());
			for (UObject* Asset : AssetsToDelete)
			{
				ObjectsToDelete.Add(Asset);
			}
			ObjectTools::ForceDeleteObjects(ObjectsToDelete, false);
			AssetsToDelete.Empty();

			if (MapWorld != nullptr)
			{
				UnloadMapWorld();
			}
			if (ReloadedMapPackage != nullptr)
			{
				FText ErrorMessage;
				UPackageTools::UnloadPackages({ ReloadedMapPackage }, ErrorMessage, /*bUnloadDirtyPackages*/ true);
				ReloadedMapPackage = nullptr;
			}
			if (!MapFilename.IsEmpty())
			{
				IFileManager::Get().Delete(*MapFilename, false, true, true);
				MapFilename.Reset();
			}

			TestContext.Reset();
		});

		Describe("AssetComponentRegistration", [this]()
		{
			It("RegistersThePackedMeshAsAnAssetComponentAssetClass", [this]()
			{
				// The base-class enumeration accessor only ever reports the first asset class registered for a component base, so this checks the asset-class direction instead.
				ENTITY_TEST_TRUE(TEXT("Packed mesh is a registered asset component asset class"), FAssetComponentHelpers::IsAssetComponentAssetClass(UPackedMesh::StaticClass()));
				ENTITY_TEST_TRUE(TEXT("Packed mesh class path is registered"), FAssetComponentHelpers::IsAssetComponentAssetClassPath(UPackedMesh::StaticClass()->GetClassPathName()));
			});

			It("ReadsTheAssetPathBackFromAComponentReferencingAStandalonePackedMesh", [this]()
			{
				// Reading a component's asset goes through the utilities of its component class, which the component editor registered for mesh_component.
				UPackedMesh* PackedMesh = MakeStandalonePackedMesh();
				ENTITY_TEST_NOT_NULL(TEXT("Standalone packed mesh built"), PackedMesh);

				verse::entity* Entity = NewObject<verse::entity>(World, NAME_None, RF_Transient);
				verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(Entity, NAME_None, RF_Transient);
				verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(MeshComponent, NAME_None, RF_Transient);
				Wrapper->SetAssetPath(PackedMesh->GetPathName());
				MeshComponent->Mesh.Init(Wrapper, MeshComponent);

				ENTITY_TEST_EQUAL(TEXT("Editor utilities report the packed mesh path"), FTopLevelAssetPath(PackedMesh), FAssetComponentHelpers::GetAssetPathFromComponent(MeshComponent));
			});

			It("FindsTheComponentClassOfADroppedStandalonePackedMesh", [this]()
			{
				// A drop or a pick resolves the component class through the utilities registered for the asset class. No component class is
				// generated for a packed mesh built here, so the one generated for the engine cube stands in, its defaults pointed at the packed mesh.
				UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				ENTITY_TEST_NOT_NULL(TEXT("Engine cube loaded"), Cube);
				const TSubclassOf<verse::component> CubeComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(FAssetData(Cube));
				if (CubeComponentClass.Get() == nullptr)
				{
					AddInfo(TEXT("Skipped: no mesh_component class is generated for the engine cube in this editor"));
					return;
				}
				verse::mesh_component* CubeComponentDefaults = CastChecked<verse::mesh_component>(CubeComponentClass->GetDefaultObject(false));
				ENTITY_TEST_TRUE(TEXT("The cube component class names a mesh"), CubeComponentDefaults->Mesh.Get().IsInitialized());

				UPackedMesh* PackedMesh = MakeStandalonePackedMesh();
				ENTITY_TEST_NOT_NULL(TEXT("Standalone packed mesh built"), PackedMesh);

				verse::mesh* CubeMesh = CubeComponentDefaults->Mesh.Get().Get();
				const FString CubeAssetPath = CubeMesh->GetSoftObjectPath().ToString();
				CubeMesh->SetAssetPath(PackedMesh->GetPathName());
				ON_SCOPE_EXIT
				{
					CubeMesh->SetAssetPath(CubeAssetPath);
				};
				ENTITY_TEST_TRUE(TEXT("The packed mesh resolves to the component class whose mesh it is"), FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(FAssetData(PackedMesh)) == CubeComponentClass);
			});
		});

		Describe("PrimitiveIdsToIgnore", [this]()
		{
			It("ReturnsEveryBatchPrimitiveIdForAPackedMeshEntity", [this]()
			{
				// The primitive ids come from the scene proxies, which the null scene never creates.
				if (!FApp::CanEverRender())
				{
					AddInfo(TEXT("Skipped without a renderer: the null scene creates no scene proxies for this spec to inspect"));
					return;
				}

				// Two batches (one per mesh) so reporting only the first batch primitive is detected.
				FPackedMeshBuildInput Input;
				FPackedMeshBuildInput::FInstance& CubeInstance = Input.Instances.AddDefaulted_GetRef();
				CubeInstance.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				FPackedMeshBuildInput::FInstance& SphereInstance = Input.Instances.AddDefaulted_GetRef();
				SphereInstance.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
				SphereInstance.Transform = FTransform(FQuat::Identity, FVector(200.0, 0.0, 0.0));
				UPackedMesh* PackedMesh = FPackedMeshBuilder::Build(Input, World);
				ENTITY_TEST_NOT_NULL(TEXT("Packed mesh built"), PackedMesh);
				ENTITY_TEST_EQUAL(TEXT("Two batches built"), 2, PackedMesh->Batches.Num());

				verse::entity* Entity = NewObject<verse::entity>(World, NAME_None, RF_Transient);
				verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None, RF_Transient);
				verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(Entity, NAME_None, RF_Transient);
				verse::packed_mesh* Wrapper = NewObject<verse::packed_mesh>(MeshComponent, NAME_None, RF_Transient);
				Wrapper->SetAssetPath(PackedMesh->GetPathName());
				MeshComponent->Mesh.Init(Wrapper, MeshComponent);
				TArray<TNotNull<verse::component*>, TInlineAllocator<2>> Components;
				Components.Add(TransformComponent);
				Components.Add(MeshComponent);
				Entity->AddComponentsNative(Components);

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				ON_SCOPE_EXIT
				{
					FEntityTestHelpers::RemoveTedsEntityData(Entity);
					FEntityAutomationAccess::Shutdown(Entity, World);
				};
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);

				TSet<FPrimitiveComponentId> ExpectedIds;
				TArray<IPrimitiveComponent*> Primitives;
				TComponentInterfaceProvider<IPrimitiveComponent>::Provides(MeshComponent, Primitives);
				for (const IPrimitiveComponent* Primitive : Primitives)
				{
					if (const FPrimitiveSceneProxy* Proxy = Primitive->GetSceneProxy())
					{
						ExpectedIds.Add(Proxy->GetPrimitiveComponentId());
					}
				}
				ENTITY_TEST_EQUAL(TEXT("Both batch primitives registered with the scene"), 2, ExpectedIds.Num());

				UEntityElementWorldInterface* WorldInterface = NewObject<UEntityElementWorldInterface>();
				const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true);
				ENTITY_TEST_TRUE(TEXT("Typed element handle acquired for the entity"), Handle.IsSet());

				TSet<FPrimitiveComponentId> IgnoreIds;
				const bool bFoundPrimitives = WorldInterface->GetPrimitiveIdsToIgnore(Handle, IgnoreIds, false);
				ENTITY_TEST_TRUE(TEXT("GetPrimitiveIdsToIgnore reports it found primitives"), bFoundPrimitives);
				ENTITY_TEST_EQUAL(TEXT("Every batch primitive is ignored, not just the first"), ExpectedIds.Num(), IgnoreIds.Num());
				for (const FPrimitiveComponentId& ExpectedId : ExpectedIds)
				{
					ENTITY_TEST_TRUE(TEXT("Batch primitive id is in the ignore set"), IgnoreIds.Contains(ExpectedId));
				}

				TSet<FPrimitiveComponentId> IgnoreIdsWithSubElements;
				const bool bFoundPrimitivesWithSubElements = WorldInterface->GetPrimitiveIdsToIgnore(Handle, IgnoreIdsWithSubElements, true);
				ENTITY_TEST_TRUE(TEXT("GetPrimitiveIdsToIgnore with sub elements reports it found primitives"), bFoundPrimitivesWithSubElements);
				ENTITY_TEST_EQUAL(TEXT("Every batch primitive is ignored with sub elements too"), ExpectedIds.Num(), IgnoreIdsWithSubElements.Num());
			});
		});

		Describe("EntityDuplicate", [this]()
		{
			It("GivesTheCopyItsOwnInlinedPackedMeshWithEveryInstance", [this]()
			{
				DuplicatePackedMeshEntityAndCheckTheCopy();
			});

			It("ClearsThePastedReferenceWhenTheInlinedPackedMeshIsNotInThePastedEntity", [this]()
			{
				verse::entity* SourceEntity = MakeInlinedPackedMeshEntity();
				ENTITY_TEST_NOT_NULL(TEXT("Source packed mesh entity with an inlined packed mesh"), SourceEntity);
				verse::mesh_component* SourceMeshComponent = SourceEntity->GetComponentByType<verse::mesh_component>();
				ENTITY_TEST_NOT_NULL(TEXT("Source mesh component"), SourceMeshComponent);
				UPackedMesh* SourcePackedMesh = Cast<UPackedMesh>(SourceMeshComponent->GetUEAsset());
				ENTITY_TEST_NOT_NULL(TEXT("Source mesh component resolves its packed mesh"), SourcePackedMesh);

				UEntityElementWorldInterface* WorldInterface = GetMutableDefault<UEntityElementWorldInterface>();
				const FTypedElementHandle SourceHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(SourceEntity, true);
				ENTITY_TEST_TRUE(TEXT("Typed element handle acquired for the source"), SourceHandle.IsSet());
				FStringOutputDevice CopyText;
				WorldInterface->CopyElements(MakeArrayView(&SourceHandle, 1), CopyText);

				// The copy's reference names a packed mesh the pasted entity does not hold, and the wrapper block also carries an
				// asset path naming the source's packed mesh, so the paste must clear both rather than let it resolve another
				// entity's packed mesh.
				FString Text = CopyText;
				const int32 ReferenceStart = Text.Find(TEXT("CustomProperties InlinedPackedMesh"), ESearchCase::CaseSensitive);
				ENTITY_TEST_TRUE(TEXT("Copy text carries the wrapper's inlined packed mesh reference"), ReferenceStart != INDEX_NONE);
				const int32 PathValueStart = Text.Find(TEXT("Path="), ESearchCase::CaseSensitive, ESearchDir::FromStart, ReferenceStart) + FCString::Strlen(TEXT("Path="));
				int32 PathValueEnd = PathValueStart;
				while (PathValueEnd < Text.Len() && Text[PathValueEnd] != TEXT('\r') && Text[PathValueEnd] != TEXT('\n'))
				{
					++PathValueEnd;
				}
				ENTITY_TEST_TRUE(TEXT("The reference line has a path"), PathValueStart > ReferenceStart && PathValueEnd > PathValueStart);
				Text.RemoveAt(PathValueStart, PathValueEnd - PathValueStart);
				Text.InsertAt(PathValueStart, TEXT("MissingPackedMesh"));
				const int32 ReferenceLineStart = Text.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromEnd, ReferenceStart) + 1;
				const FString Indent = Text.Mid(ReferenceLineStart, ReferenceStart - ReferenceLineStart);
				Text.InsertAt(ReferenceLineStart, FString::Printf(TEXT("%sAssetForEditor=\"%s\"\r\n"), *Indent, *FSoftObjectPath(SourcePackedMesh).ToString()));

				AddExpectedMessage(TEXT("the inlined packed mesh was not found in the pasted entity"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
				TSharedPtr<FWorldElementPasteImporter> Importer = WorldInterface->GetPasteImporter();
				FWorldElementPasteImporter::FContext Context;
				Context.World = World;
				Context.Text = FStringView(Text);
				Importer->Import(Context);
				const TArray<FTypedElementHandle> NewElements = Importer->GetImportedElements();
				ENTITY_TEST_EQUAL(TEXT("Paste creates one entity"), NewElements.Num(), 1);
				verse::entity* PastedEntity = UE::EntityTypedElementSupport::GetEntity(NewElements[0]);
				ENTITY_TEST_NOT_NULL(TEXT("Pasted entity"), PastedEntity);
				verse::mesh_component* PastedMeshComponent = PastedEntity->GetComponentByType<verse::mesh_component>();
				ENTITY_TEST_NOT_NULL(TEXT("Pasted mesh component"), PastedMeshComponent);
				verse::packed_mesh* PastedWrapper = Cast<verse::packed_mesh>(PastedMeshComponent->Mesh.Get().Get());
				ENTITY_TEST_NOT_NULL(TEXT("Pasted packed_mesh wrapper"), PastedWrapper);

				ENTITY_TEST_NULL(TEXT("Pasted wrapper holds no inlined packed mesh"), PastedWrapper->GetInlinedPackedMesh());
				ENTITY_TEST_NULL(TEXT("Pasted mesh component resolves nothing, never the source packed mesh"), PastedMeshComponent->GetUEAsset());
				ENTITY_TEST_TRUE(TEXT("Pasted wrapper records no asset path"), PastedWrapper->GetSoftObjectPath().IsNull());
				ENTITY_TEST_TRUE(TEXT("Source mesh component still resolves the source packed mesh"), SourceMeshComponent->GetUEAsset() == SourcePackedMesh);
			});

			It("KeepsThePastedCopyWithItsOwnPackedMeshAcrossAMapSaveAndReload", [this]()
			{
				UseNewMapWorld();
				verse::entity* SourceEntity = MakeInlinedPackedMeshEntity();
				ENTITY_TEST_NOT_NULL(TEXT("Source packed mesh entity with an inlined packed mesh"), SourceEntity);
				const FString SourceEntityPath = SourceEntity->GetPathName();

				FString PastedEntityPath;
				{
					UEntityElementWorldInterface* WorldInterface = GetMutableDefault<UEntityElementWorldInterface>();
					const FTypedElementHandle SourceHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(SourceEntity, true);
					ENTITY_TEST_TRUE(TEXT("Typed element handle acquired for the source"), SourceHandle.IsSet());
					TArray<FTypedElementHandle> NewElements;
					WorldInterface->DuplicateElements(MakeArrayView(&SourceHandle, 1), World, FVector::ZeroVector, NewElements);
					ENTITY_TEST_EQUAL(TEXT("Duplicate pastes one entity"), NewElements.Num(), 1);
					verse::entity* PastedEntity = UE::EntityTypedElementSupport::GetEntity(NewElements[0]);
					ENTITY_TEST_NOT_NULL(TEXT("Pasted entity"), PastedEntity);
					verse::mesh_component* PastedMeshComponent = PastedEntity->GetComponentByType<verse::mesh_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Pasted mesh component"), PastedMeshComponent);
					UPackedMesh* PastedPackedMesh = Cast<UPackedMesh>(PastedMeshComponent->GetUEAsset());
					ENTITY_TEST_NOT_NULL(TEXT("Pasted mesh component resolves a packed mesh"), PastedPackedMesh);
					ENTITY_TEST_TRUE(TEXT("Pasted packed mesh is inlined in the pasted entity"), PastedPackedMesh->GetOuter() == PastedEntity);
					PastedEntityPath = PastedEntity->GetPathName();
				}

				ENTITY_TEST_TRUE(TEXT("Map saved"), SaveMapWorld());
				ENTITY_TEST_TRUE(TEXT("Map world unloaded"), UnloadMapWorld());
				ReloadedMapPackage = LoadPackage(nullptr, *MapFilename, LOAD_None);
				ENTITY_TEST_NOT_NULL(TEXT("Map reloaded"), ReloadedMapPackage);

				verse::entity* ReloadedCopy = FindObject<verse::entity>(nullptr, *PastedEntityPath);
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded copy"), ReloadedCopy);
				verse::mesh_component* CopyMeshComponent = ReloadedCopy->GetComponentByType<verse::mesh_component>();
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded copy's mesh component"), CopyMeshComponent);
				UPackedMesh* CopyPackedMesh = Cast<UPackedMesh>(CopyMeshComponent->GetUEAsset());
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded copy resolves a packed mesh"), CopyPackedMesh);
				ENTITY_TEST_TRUE(TEXT("Reloaded copy resolves the packed mesh inlined in itself"), CopyPackedMesh->GetOuter() == ReloadedCopy);
				ENTITY_TEST_EQUAL(TEXT("Reloaded copy kept every pasted instance"), CopyPackedMesh->GetNumInstances(), 5);
				ENTITY_TEST_TRUE(TEXT("Reloaded copy's wrapper carries no soft path"), CarriesNoSoftPath(*CopyMeshComponent));

				verse::entity* ReloadedSource = FindObject<verse::entity>(nullptr, *SourceEntityPath);
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded source"), ReloadedSource);
				verse::mesh_component* SourceMeshComponent = ReloadedSource->GetComponentByType<verse::mesh_component>();
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded source's mesh component"), SourceMeshComponent);
				UPackedMesh* SourcePackedMesh = Cast<UPackedMesh>(SourceMeshComponent->GetUEAsset());
				ENTITY_TEST_NOT_NULL(TEXT("Reloaded source resolves a packed mesh"), SourcePackedMesh);
				ENTITY_TEST_TRUE(TEXT("Reloaded source resolves its own packed mesh, not the copy's"), SourcePackedMesh->GetOuter() == ReloadedSource && SourcePackedMesh != CopyPackedMesh);
				ENTITY_TEST_EQUAL(TEXT("Reloaded source kept its instances"), SourcePackedMesh->GetNumInstances(), 5);
			});
		});

		Describe("AssetDefinition", [this]()
		{
			It("IsRegisteredForUPackedMesh", [this]()
			{
				const UAssetDefinition* Definition = UAssetDefinitionRegistry::Get()->GetAssetDefinitionForClass(UPackedMesh::StaticClass());
				ENTITY_TEST_NOT_NULL(TEXT("Asset definition registered"), Definition);
				ENTITY_TEST_EQUAL(TEXT("Display name"), FString(TEXT("Packed Mesh")), Definition->GetAssetDisplayName().ToString());
			});
		});

#if WITH_VERSE_COMPILER
		Describe("Reflector", [this]()
		{
			It("EmitsAMeshTypedOverrideAndNeverNamesTheInternalType", [this]()
			{
				const verse::MeshReflection::PackedMeshInstancedReflection Reflector(verse::packed_mesh::StaticClass()->GetName());
				const uLang::CUTF8String Declaration = Reflector.GetMeshOverrideDeclaration("/Game/Test/Asm.Asm");
				const FString DeclarationString(UTF8_TO_TCHAR(Declaration.AsCString()));
				ENTITY_TEST_TRUE(TEXT("Override typed as the base mesh"), DeclarationString.Contains(TEXT("Mesh<override>:(/Verse.org/Assets:)mesh = MakeAsset((/Verse.org/Assets:)mesh, \"/Game/Test/Asm.Asm\")")));
				ENTITY_TEST_FALSE(TEXT("Override never names packed_mesh"), DeclarationString.Contains(TEXT("packed_mesh")));
			});

			It("ReflectsForAProjectWithoutInternalAccessOnlyThroughTheAssetsPackedMeshConfigEntry", [this]()
			{
				// A creator project does not require the internal API, so only a Verse asset config entry keyed by the
				// wrapper's UE name exposes standalone packed meshes to it. Drives the same query Solaris runs per asset.
				UVerseClass* WrapperClass = Cast<UVerseClass>(verse::packed_mesh::StaticClass());
				UVerseClass* PublifiedClass = Cast<UVerseClass>(verse::mesh::StaticClass());
				ENTITY_TEST_NOT_NULL(TEXT("Wrapper is a Verse class"), WrapperClass);
				ENTITY_TEST_NOT_NULL(TEXT("Mesh is a Verse class"), PublifiedClass);
				const FVniTypeDesc* ClassDesc = WrapperClass->GetNativeTypeDesc();
				const FVniTypeDesc* PublifiedClassDesc = PublifiedClass->GetNativeTypeDesc();
				ENTITY_TEST_NOT_NULL(TEXT("Wrapper type description"), ClassDesc);
				ENTITY_TEST_NOT_NULL(TEXT("Mesh type description"), PublifiedClassDesc);
				ENTITY_TEST_EQUAL(TEXT("Config key is the wrapper's UE name"), FString(TEXT("Assets_packed_mesh")), FString(ClassDesc->UEName));

				const Verse::AssetReflection::FAssetType AssetType{ .ClassDesc = *ClassDesc, .PublifiedClassDesc = *PublifiedClassDesc, .bIsInternal = true };
				const FAssetData AssetData(FName(TEXT("/Game/Test/PM_Creator")), FName(TEXT("/Game/Test")), FName(TEXT("PM_Creator")), UPackedMesh::StaticClass()->GetClassPathName());
				const verse::MeshReflection::PackedMeshInstancedReflection Reflector(verse::packed_mesh::StaticClass()->GetName());
				const FArrayProperty* AssetConfigsProperty = FindFProperty<FArrayProperty>(UVerseAssetsConfig::StaticClass(), TEXT("AssetConfigs"));
				ENTITY_TEST_NOT_NULL(TEXT("AssetConfigs property"), AssetConfigsProperty);

				const uint32 UploadedAtVersion = 4410;
				auto QueryDefinitions = [&AssetType, &AssetData, &Reflector, AssetConfigsProperty, UploadedAtVersion](const TCHAR* ConfigKey, bool bProjectRequiresInternalAPI, TArray<FString>& OutDefinitionNames, bool bIsSceneGraphEnabled = true, uint32 ParameterizedVersion = 0) -> bool
				{
					UVerseAssetsConfig* AssetsConfig = NewObject<UVerseAssetsConfig>(GetTransientPackage());
					// The new object starts from the class default, which holds the project's own entries (a project with
					// VerseFortnite already lists Assets_packed_mesh), so each query starts from an empty list.
					TArray<FVerseAssetConfig>& AssetConfigs = *AssetConfigsProperty->ContainerPtrToValuePtr<TArray<FVerseAssetConfig>>(AssetsConfig);
					AssetConfigs.Reset();
					if (ConfigKey != nullptr)
					{
						FVerseAssetConfig& Entry = AssetConfigs.AddDefaulted_GetRef();
						Entry.AssetType = ConfigKey;
						Entry.PublicVersion = UploadedAtVersion;
						Entry.ParameterizedVersion = ParameterizedVersion != 0 ? ParameterizedVersion : UploadedAtVersion;
					}
					const Verse::AssetReflection::FAsset Asset{ .Data = AssetData, .Type = AssetType, .RedirectorTarget = FAssetData(), .AssetTypeConfig = AssetsConfig->GetAssetConfig(AssetType.ClassDesc.UEName) };
					const Verse::AssetReflection::FInstancedAssetQueryInput Input{ .Asset = Asset, .AssetsConfig = *AssetsConfig, .bIsSceneGraphEnabled = bIsSceneGraphEnabled, .bProjectRequiresInternalAPI = bProjectRequiresInternalAPI, .VerseUploadedAtFNVersion = UploadedAtVersion };
					TSet<FString> LoadingAssets;
					TArray<int> LoadingAssetIds;
					Verse::AssetReflection::FInstancedAssetQueryOutput Output(LoadingAssets, LoadingAssetIds);
					const bool bReflected = Reflector.Query(Output, Input);
					for (const Verse::AssetReflection::FDefinition& Definition : Output.Definitions)
					{
						OutDefinitionNames.Add(Definition.Name);
					}
					return bReflected;
				};

				TArray<FString> CreatorDefinitions;
				ENTITY_TEST_TRUE(TEXT("A creator project with the Assets_packed_mesh entry reflects the packed mesh"), QueryDefinitions(TEXT("Assets_packed_mesh"), false, CreatorDefinitions));
				ENTITY_TEST_TRUE(TEXT("It gets the mesh_component subclass"), CreatorDefinitions.Contains(TEXT("PM_Creator")));
				// The mesh_component subclass is the only user-facing type. A per-asset mesh value would let Verse pass a
				// packed mesh wherever a mesh is accepted, including actor APIs that cannot render it.
				ENTITY_TEST_FALSE(TEXT("It gets no asset value"), CreatorDefinitions.Contains(TEXT("PM_Creator_asset")));
				ENTITY_TEST_EQUAL(TEXT("The subclass is the only definition"), 1, CreatorDefinitions.Num());

				TArray<FString> StaleKeyDefinitions;
				ENTITY_TEST_FALSE(TEXT("An entry keyed by the pre-move UE name exposes nothing"), QueryDefinitions(TEXT("packed_mesh"), false, StaleKeyDefinitions));

				TArray<FString> NoConfigDefinitions;
				ENTITY_TEST_FALSE(TEXT("A creator project without an entry reflects nothing"), QueryDefinitions(nullptr, false, NoConfigDefinitions));

				TArray<FString> InternalDefinitions;
				ENTITY_TEST_TRUE(TEXT("A project requiring the internal API needs no entry"), QueryDefinitions(nullptr, true, InternalDefinitions));
				ENTITY_TEST_FALSE(TEXT("An internal project gets no asset value either"), InternalDefinitions.Contains(TEXT("PM_Creator_asset")));
				ENTITY_TEST_EQUAL(TEXT("An internal project gets only the subclass"), 1, InternalDefinitions.Num());

				// Solaris bypasses the reflector without Scene Graph or without instanced access, and its fallback is a plain
				// mesh value named after the asset. Packed meshes must get nothing in those cases.
				TArray<FString> NoSceneGraphDefinitions;
				QueryDefinitions(TEXT("Assets_packed_mesh"), false, NoSceneGraphDefinitions, false);
				TestTrue(TEXT("A project without Scene Graph gets no definition"), NoSceneGraphDefinitions.IsEmpty());

				TArray<FString> InternalNoSceneGraphDefinitions;
				QueryDefinitions(nullptr, true, InternalNoSceneGraphDefinitions, false);
				TestTrue(TEXT("An internal project without Scene Graph gets no definition"), InternalNoSceneGraphDefinitions.IsEmpty());

				TArray<FString> NotYetParameterizedDefinitions;
				QueryDefinitions(TEXT("Assets_packed_mesh"), false, NotYetParameterizedDefinitions, true, UploadedAtVersion + 1);
				TestTrue(TEXT("A config entry public before it is parameterized gives no definition"), NotYetParameterizedDefinitions.IsEmpty());

				ENTITY_TEST_NOT_NULL(TEXT("Valkyrie.EnablePropertyReflection exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("Valkyrie.EnablePropertyReflection")));
				TArray<FString> NoPropertyReflectionDefinitions;
				{
					const FScopedCVar<bool> PropertyReflectionOff(TEXT("Valkyrie.EnablePropertyReflection"), false);
					QueryDefinitions(nullptr, true, NoPropertyReflectionDefinitions);
				}
				TestTrue(TEXT("Property reflection switched off gives no definition"), NoPropertyReflectionDefinitions.IsEmpty());
			});

			It("AliasesARedirectorOnlyWhilePackedMeshReflectionIsEnabled", [this]()
			{
				// The alias names the class its target generates, which only exists in the digest while packed mesh reflection is
				// enabled. Solaris routes a redirector to its alias fragment without the query that checks that setting.
				UVerseClass* WrapperClass = Cast<UVerseClass>(verse::packed_mesh::StaticClass());
				UVerseClass* PublifiedClass = Cast<UVerseClass>(verse::mesh::StaticClass());
				ENTITY_TEST_NOT_NULL(TEXT("Wrapper is a Verse class"), WrapperClass);
				ENTITY_TEST_NOT_NULL(TEXT("Mesh is a Verse class"), PublifiedClass);
				const FVniTypeDesc* ClassDesc = WrapperClass->GetNativeTypeDesc();
				const FVniTypeDesc* PublifiedClassDesc = PublifiedClass->GetNativeTypeDesc();
				ENTITY_TEST_NOT_NULL(TEXT("Wrapper type description"), ClassDesc);
				ENTITY_TEST_NOT_NULL(TEXT("Mesh type description"), PublifiedClassDesc);

				const Verse::AssetReflection::FAssetType AssetType{ .ClassDesc = *ClassDesc, .PublifiedClassDesc = *PublifiedClassDesc, .bIsInternal = true };
				const FAssetData RedirectorData(FName(TEXT("/Game/Test/PM_Old")), FName(TEXT("/Game/Test")), FName(TEXT("PM_Old")), UPackedMesh::StaticClass()->GetClassPathName());
				const FAssetData TargetData(FName(TEXT("/Game/Test/PM_New")), FName(TEXT("/Game/Test")), FName(TEXT("PM_New")), UPackedMesh::StaticClass()->GetClassPathName());
				UVerseAssetsConfig* AssetsConfig = NewObject<UVerseAssetsConfig>(GetTransientPackage());
				const Verse::AssetReflection::FAsset Asset{ .Data = RedirectorData, .Type = AssetType, .RedirectorTarget = TargetData, .AssetTypeConfig = AssetsConfig->GetAssetConfig(AssetType.ClassDesc.UEName) };
				const Verse::AssetReflection::FInstancedAssetQueryInput Input{ .Asset = Asset, .AssetsConfig = *AssetsConfig, .bIsSceneGraphEnabled = true, .bProjectRequiresInternalAPI = true, .bIsRedirector = true, .VerseUploadedAtFNVersion = 4410 };
				const verse::MeshReflection::PackedMeshInstancedReflection Reflector(verse::packed_mesh::StaticClass()->GetName());

				// A class alias is a fragment with no definition of its own, so the fragments are what is counted.
				auto CountFragments = [&Reflector, &Input]() -> int32
				{
					TSet<FString> LoadingAssets;
					TArray<int> LoadingAssetIds;
					Verse::AssetReflection::FInstancedAssetQueryOutput Output(LoadingAssets, LoadingAssetIds);
					Reflector.Query(Output, Input);
					return Output.Fragments.Num();
				};

				{
					const FScopedCVar<bool> ReflectionOn(TEXT("SceneGraph.PackedMesh.EnableVerseReflection"), true);
					ENTITY_TEST_EQUAL(TEXT("A redirector is aliased while packed mesh reflection is enabled"), 1, CountFragments());
				}
				{
					const FScopedCVar<bool> ReflectionOff(TEXT("SceneGraph.PackedMesh.EnableVerseReflection"), false);
					ENTITY_TEST_EQUAL(TEXT("A redirector gets no alias while packed mesh reflection is disabled"), 0, CountFragments());
				}
			});

			It("ParsesTheUniqueMaterialsTagIntoSlotNamesAndPaths", [this]()
			{
				TArray<TPair<FName, FString>> Slots;
				verse::MeshReflection::PackedMeshInstancedReflection::ParseUniqueMaterialsTag(TEXT("Bark=/Game/M/Bark.Bark;Bark_1=/Game/N/Bark.Bark"), Slots);
				ENTITY_TEST_EQUAL(TEXT("Two slots"), 2, Slots.Num());
				ENTITY_TEST_EQUAL(TEXT("First slot name"), FName("Bark"), Slots[0].Key);
				ENTITY_TEST_EQUAL(TEXT("First slot path"), FString(TEXT("/Game/M/Bark.Bark")), Slots[0].Value);
				ENTITY_TEST_EQUAL(TEXT("Second slot name"), FName("Bark_1"), Slots[1].Key);
			});

			It("FoldsItsConsoleVariablesIntoTheReflectionConfigHash", [this]()
			{
				// Solaris keys the cached asset manifest on this hash, so a setting that changes the reflected output must change it too.
				const verse::MeshReflection::PackedMeshInstancedReflection Reflector(verse::packed_mesh::StaticClass()->GetName());
				for (const TCHAR* ConsoleVariableName : { TEXT("SceneGraph.PackedMesh.EnableVerseReflection"), TEXT("SceneGraph.PackedMesh.FilterOutPropertyNamedMesh") })
				{
					IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(ConsoleVariableName);
					ENTITY_TEST_NOT_NULL(TEXT("The reflection console variable exists"), ConsoleVariable);
					const uint32 HashBefore = Reflector.GetReflectionConfigHash();
					uint32 HashToggled = HashBefore;
					{
						const FScopedCVar<bool> Toggled(ConsoleVariableName, !ConsoleVariable->GetBool());
						HashToggled = Reflector.GetReflectionConfigHash();
					}
					TestNotEqual(FString::Printf(TEXT("Toggling %s changes the reflection config hash"), ConsoleVariableName), HashToggled, HashBefore);
					TestEqual(FString::Printf(TEXT("Restoring %s restores the reflection config hash"), ConsoleVariableName), Reflector.GetReflectionConfigHash(), HashBefore);
				}
			});

			It("FiltersTheNamedGuardSlotsWhileSubstitutingADefaultMaterialForTheNullPathSlot", [this]()
			{
				// Drives GetVersePropertiesFromObjectProperties itself (via the test-only FGuardProbeReflection
				// forwarder) with a tag holding a desynced slot name, a slot named Mesh, an unassigned material and
				// one valid slot, so the guard behavior is asserted on the real property loop instead of only on
				// what ParseUniqueMaterialsTag hands it. The desynced slot is silently dropped since it never had a
				// name, while the Mesh-named slot is expected to be reported like any other unusable identifier
				// rather than silently dropped, and the unassigned-material slot is expected to survive with a
				// substituted default material rather than being dropped, matching the loop's null-path fallback.
				FAssetDataTagMap Tags;
				Tags.Add(UPackedMesh::UniqueMaterialsTagName, TEXT("None=/Game/M/Bark.Bark;Mesh=/Game/M/Trunk.Trunk;Bark=None;Leaf=/Game/M/Leaf.Leaf"));
				const FAssetData ProbeAssetData(FName(TEXT("/Game/Test/PackedMeshEditorTest_Probe")), FName(TEXT("/Game/Test")), FName(TEXT("PackedMeshEditorTest_Probe")), UPackedMesh::StaticClass()->GetClassPathName(), Tags);

				verse::IPropertyReflection::FPropertyConversion Conversion(TEXT("PackedMeshUniqueMaterial"), "material", "(/Verse.org/Assets:)material");
				Conversion.bIsAccessible = true;
				const TArray<verse::IPropertyReflection::FPropertyConversion> PropertyConversions{ Conversion };

				const uLang::TSet<uLang::CUTF8String> ReservedWords;
				const uLang::CUTF8String GeneratedClassName("PackedMeshEditorTest_Probe");
				Verse::FIndent::FactoryType IndentFactory;
				const Verse::FIndent Indent = IndentFactory.Indent(0);

				UVerseClass* WrapperClass = Cast<UVerseClass>(verse::packed_mesh::StaticClass());
				UVerseClass* PublifiedClass = Cast<UVerseClass>(verse::mesh::StaticClass());
				const FVniTypeDesc* ClassDesc = WrapperClass != nullptr ? WrapperClass->GetNativeTypeDesc() : nullptr;
				const FVniTypeDesc* PublifiedClassDesc = PublifiedClass != nullptr ? PublifiedClass->GetNativeTypeDesc() : nullptr;
				ENTITY_TEST_NOT_NULL(TEXT("Wrapper type description"), ClassDesc);
				ENTITY_TEST_NOT_NULL(TEXT("Mesh type description"), PublifiedClassDesc);
				const Verse::AssetReflection::FAssetType AssetType{ .ClassDesc = *ClassDesc, .PublifiedClassDesc = *PublifiedClassDesc, .bIsInternal = true };

				// Packed mesh reflection reads neither the uploaded-at version nor the animation setting.
				const verse::IPropertyReflection::FPropertyGeneratorInput Input(&ProbeAssetData, AssetType, Verse::AssetReflection::EAccessLevel::Public, PropertyConversions, ReservedWords, GeneratedClassName, nullptr, Indent, false, /*InVerseUploadedAtFNVersion=*/0, /*bInIsSceneGraphAnimationEnabled=*/false);

				uLang::CUTF8StringBuilder Manifest;
				uLang::CUTF8StringBuilder DigestNotes;
				verse::IPropertyReflection::FPropertyGeneratorOutput Output(Manifest, DigestNotes);

				const FGuardProbeReflection Probe(verse::packed_mesh::StaticClass()->GetName());
				const bool bGenerated = Probe.ProbeGetVersePropertiesFromObjectProperties(Input, Output);

				ENTITY_TEST_TRUE(TEXT("Property generation succeeded"), bGenerated);
				ENTITY_TEST_EQUAL(TEXT("The None-named slot and the Mesh-named slot are filtered out, leaving the null-path slot and the valid slot"), 2, Output.ParametersFound.Num());
				if (Output.ParametersFound.Num() == 2)
				{
					const FString FirstEmittedName(UTF8_TO_TCHAR(Output.ParametersFound[0].Name.AsCString()));
					const FString SecondEmittedName(UTF8_TO_TCHAR(Output.ParametersFound[1].Name.AsCString()));
					ENTITY_TEST_EQUAL(TEXT("The null-path slot is retained under its own name rather than dropped"), FString(TEXT("Bark")), FirstEmittedName);
					ENTITY_TEST_EQUAL(TEXT("The valid slot is retained under its own name"), FString(TEXT("Leaf")), SecondEmittedName);
				}

				// The Mesh-named slot collides with the generated Mesh<override> member, so it must be reported
				// like any other unusable identifier instead of vanishing without a trace.
				ENTITY_TEST_EQUAL(TEXT("The Mesh-named slot is reported as a bad identifier"), 1, Output.ParametersBadIdentifier.Num());
				if (Output.ParametersBadIdentifier.Num() == 1)
				{
					const FString BadIdentifierName(UTF8_TO_TCHAR(Output.ParametersBadIdentifier[0].AsCString()));
					ENTITY_TEST_EQUAL(TEXT("The reported bad identifier is the Mesh slot"), FString(TEXT("Mesh")), BadIdentifierName);
				}
			});
		});
#endif // WITH_VERSE_COMPILER
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
