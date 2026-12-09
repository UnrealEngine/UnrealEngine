// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Executes the Spawn Static Mesh Entities element, and its legacy version, directly on point data and inspects the generated mesh entities.
// Fixture: a fresh Editor world per test, with a root entity to generate under. The meshes are the VerseEngineAssets basic shapes,
// whose hand-written mesh_component classes have no material field.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Assets/AssetTypes.h"
#include "Components/AssetComponentHelpers.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Elements/PCGSpawnStaticMeshEntities.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "HAL/IConsoleManager.h"
#include "LevelEntity.h"
#include "Materials/MaterialInterface.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "MeshEntityComponent.h"
#include "MeshSelectors/PCGMeshEntityDescriptor.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "MeshSelectors/PCGMeshSelectorSimpleStruct.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGObjectPropertyOverride.h"
#include "Misc/AutomationTest.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/ScopeExit.h"
#include "PCGCommon.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGElement.h"
#include "PCGEntityManagedResource.h"
#include "PCGManagedResourceContainer.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "PackageTools.h"
#include "SceneGraphUtil.h"
#include "Templates/UniquePtr.h"
#include "Tests/PCGEntityTestHelpers.h"
#include "Tests/PCGTestsCommon.h"
#include "TransformEntityComponent.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UnrealType.h"

namespace PCGSpawnStaticMeshEntitiesTests
{
	static const FSoftObjectPath CubePath(TEXT("/VerseEngineAssets/Cube.Cube"));
	static const FSoftObjectPath SpherePath(TEXT("/VerseEngineAssets/Sphere.Sphere"));

	// Not the material of a slot of the meshes above.
	static const FSoftObjectPath MaterialPath(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	BEGIN_DEFINE_SPEC(FPCGSpawnStaticMeshEntitiesSpec, "Plugins.PCG.SceneGraph.SpawnStaticMeshEntities", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TUniquePtr<PCGTestsCommon::FTestData> TestData;
		UPCGSpawnStaticMeshEntitiesSettings* Settings = nullptr;

		/** Editor world the node generates into, created for each test so the results do not depend on the editor's open map. */
		UWorld* GenerationWorld = nullptr;

		/** Entity the node generates under. The node never generates directly under the level entity. */
		verse::entity* RootEntity = nullptr;

		/** Point data the last Execute left on the output pin. */
		TArray<TStrongObjectPtr<const UPCGBasePointData>> ForwardedPoints;

		/** Replaces the settings of the test with settings of class T, keeping the execution source and the root entity. */
		template <typename T>
		T* UseSettings()
		{
			// The context reads the first settings of the input, so the previous ones must go.
			TestData->InputData.TaggedData.RemoveAll([](const FPCGTaggedData& Tagged) { return Tagged.Pin == FName("Settings"); });
			T* NewSettings = PCGTestsCommon::GenerateSettings<T>(*TestData);
			NewSettings->RootEntity = TSoftObjectPtr<UObject>(RootEntity);
			Settings = NewSettings;
			return NewSettings;
		}

		/** One point per location with a "Mesh" attribute naming MeshPath. Returns the points so a test can add attributes. */
		UPCGBasePointData* AddPoints(TConstArrayView<FVector> Locations, const FSoftObjectPath& MeshPath = CubePath)
		{
			UPCGBasePointData* Points = PCGTestsCommon::CreateRandomPointData<UPCGPointArrayData>(Locations.Num(), TestData->Seed);
			TPCGValueRange<FTransform> Transforms = Points->GetTransformValueRange();
			for (int32 Index = 0; Index < Locations.Num(); ++Index)
			{
				Transforms[Index] = FTransform(FQuat::Identity, Locations[Index]);
			}
			Points->Metadata->CreateAttribute<FSoftObjectPath>(FName("Mesh"), MeshPath, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);

			FPCGTaggedData& Tagged = TestData->InputData.TaggedData.Emplace_GetRef();
			Tagged.Data = Points;
			Tagged.Pin = PCGPinConstants::DefaultInputLabel;
			return Points;
		}

		/** Makes the node read each point's mesh from its "Mesh" attribute. */
		FPCGMeshSelectorByAttributeStruct& SelectMeshByAttribute()
		{
			if (FPCGMeshSelectorByAttributeStruct* Existing = Settings->MeshSelector.GetMutablePtr<FPCGMeshSelectorByAttributeStruct>())
			{
				return *Existing;
			}
			FPCGMeshSelectorByAttributeStruct& Selector = Settings->SetMeshSelector<FPCGMeshSelectorByAttributeStruct>();
			Selector.MeshAttribute.SetAttributeName(FName("Mesh"));
			return Selector;
		}

		FPCGMeshEntityComponentDescriptor& TemplateDescriptor()
		{
			return SelectMeshByAttribute().TemplateDescriptor.GetMutable<FPCGMeshEntityDescriptorWrapper>().Descriptor;
		}

		/**
		 * Points whose attributes override the material slots of their mesh with SlotMaterials, slot by slot. A null path leaves its slot alone.
		 * Fails the test when the mesh already draws one of the materials in its slot, which would hide the override.
		 */
		void AddPointsWithMaterialOverrides(TConstArrayView<FVector> Locations, TConstArrayView<FSoftObjectPath> SlotMaterials, const FSoftObjectPath& MeshPath = CubePath)
		{
			const UStaticMesh* Mesh = Cast<UStaticMesh>(MeshPath.TryLoad());
			UPCGBasePointData* Points = AddPoints(Locations, MeshPath);
			FPCGMeshSelectorByAttributeStruct& Selector = SelectMeshByAttribute();
			Selector.bUseAttributeMaterialOverrides = true;
			for (int32 SlotIndex = 0; SlotIndex < SlotMaterials.Num(); ++SlotIndex)
			{
				const FSoftObjectPath& SlotMaterial = SlotMaterials[SlotIndex];
				TestTrue(TEXT("The override is not the material the mesh already has"), Mesh != nullptr && (SlotMaterial.IsNull() || FSoftObjectPath(Mesh->GetMaterial(SlotIndex)) != SlotMaterial));

				const FName AttributeName(*FString::Printf(TEXT("Material%d"), SlotIndex));
				Points->Metadata->CreateAttribute<FSoftObjectPath>(AttributeName, SlotMaterial, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
				Selector.MaterialOverrideAttributes.AddUnique(AttributeName);
			}
		}

		void Execute()
		{
			FPCGElementPtr Element = TestData->Settings->GetElement();
			TUniquePtr<FPCGContext> Context = TestData->InitializeTestContext();
			while (!Element->Execute(Context.Get()))
			{
				// The loader resumes a paused element from a later frame, which a test never reaches: finish the load here instead.
				if (Context->bIsPaused)
				{
					FlushAsyncLoading();
					Context->bIsPaused = false;
				}
			}

			ForwardedPoints.Reset();
			for (const FPCGTaggedData& Output : Context->OutputData.TaggedData)
			{
				if (const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Output.Data))
				{
					ForwardedPoints.Emplace(Points);
				}
			}
			FPCGContext::Release(Context.Release());
		}

		struct FSlicedRun
		{
			int32 NumCalls = 0;
			int32 NumCallsThatSpawned = 0;
			int32 MaxSpawnedInOneCall = 0;
			int32 NumSpawned = 0;
			bool bDone = false;
		};

		/**
		 * Executes with the given frame end time before every call: 0 spends the budget after the first entity, a far
		 * future time never does. Stops early once StopAfterSpawned entities exist, aborting the element. AfterCall
		 * runs after every call.
		 */
		FSlicedRun ExecuteWithEndTime(double EndTime, int32 StopAfterSpawned = TNumericLimits<int32>::Max(), TFunction<void(const FSlicedRun&)> AfterCall = nullptr)
		{
			FPCGElementPtr Element = TestData->Settings->GetElement();
			TUniquePtr<FPCGContext> Context = TestData->InitializeTestContext();
			FSlicedRun Run;
			while (!Run.bDone && Run.NumSpawned < StopAfterSpawned)
			{
				const int32 NumBefore = RootEntity->GetEntities().Num();
				Context->AsyncState.EndTime = EndTime;
				Run.bDone = Element->Execute(Context.Get());
				if (Context->bIsPaused)
				{
					FlushAsyncLoading();
					Context->bIsPaused = false;
				}

				const int32 NumSpawnedInCall = RootEntity->GetEntities().Num() - NumBefore;
				++Run.NumCalls;
				Run.NumCallsThatSpawned += NumSpawnedInCall > 0 ? 1 : 0;
				Run.MaxSpawnedInOneCall = FMath::Max(Run.MaxSpawnedInOneCall, NumSpawnedInCall);
				Run.NumSpawned += NumSpawnedInCall;
				if (AfterCall)
				{
					AfterCall(Run);
				}
			}

			if (!Run.bDone)
			{
				Element->Abort(Context.Get());
			}
			FPCGContext::Release(Context.Release());
			return Run;
		}

		int32 NumManagedEntities()
		{
			int32 Num = 0;
			for (UPCGManagedEntities* Managed : ManagedEntities())
			{
				Num += Managed->GeneratedEntities.Num();
			}
			return Num;
		}

		/** Five points along X with the cube, read by attribute. */
		void AddFivePoints()
		{
			AddPoints({ FVector(0.0), FVector(200.0, 0.0, 0.0), FVector(400.0, 0.0, 0.0), FVector(600.0, 0.0, 0.0), FVector(800.0, 0.0, 0.0) });
			SelectMeshByAttribute();
		}

		void UseGameWorld()
		{
			PCGEntityTestHelpers::DestroyTestWorld(GenerationWorld);
			GenerationWorld = PCGEntityTestHelpers::CreateTestWorld(EWorldType::Game);
			TestData->TestPCGComponent = PCGEntityTestHelpers::CreateExecutionSource(*GenerationWorld);
			RootEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(GenerationWorld)
				.SetEntityName(FName("SpawnStaticMeshEntitiesGameRoot"))
				.SetInitialTransform(FTransform(FQuat::Identity, FVector(1000.0, 2000.0, 0.0))));
			Settings->RootEntity = TSoftObjectPtr<UObject>(RootEntity);
		}

		/** Every point has its entity, at its location relative to the root entity, and every entity is in one managed resource. */
		void TestEveryPointSpawnedOnce(const TCHAR* What)
		{
			const TArray<verse::entity*> Entities = GeneratedEntities();
			TestEqual(FString::Printf(TEXT("%s: one entity per point under the root entity"), What), RootEntity->GetEntities().Num(), 5);
			TestEqual(FString::Printf(TEXT("%s: every entity is in the managed resource"), What), NumManagedEntities(), 5);
			TestEqual(FString::Printf(TEXT("%s: one managed resource holds them"), What), ManagedEntities().FilterByPredicate([](const UPCGManagedEntities* Managed) { return !Managed->GeneratedEntities.IsEmpty(); }).Num(), 1);
			for (int32 Index = 0; Index < 5; ++Index)
			{
				TestNotNull(FString::Printf(TEXT("%s: entity of point %d"), What, Index), EntityAt(Entities, FVector(200.0 * Index, 0.0, 0.0) - FVector(1000.0, 2000.0, 0.0)));
			}
		}

		TArray<UPCGManagedEntities*> ManagedEntities()
		{
			TArray<UPCGManagedEntities*> Result;
			FPCGManagedResourceContainerHelper Helper(TestData->TestPCGComponent);
			Helper.ForEachManagedResource([&Result](UPCGManagedResource* Resource)
			{
				if (UPCGManagedEntities* Entities = Cast<UPCGManagedEntities>(Resource))
				{
					Result.Add(Entities);
				}
			});
			return Result;
		}

		TArray<verse::entity*> GeneratedEntities()
		{
			TArray<verse::entity*> Result;
			for (UPCGManagedEntities* Managed : ManagedEntities())
			{
				for (const TSoftObjectPtr<UObject>& Soft : Managed->GeneratedEntities)
				{
					if (verse::entity* Entity = Cast<verse::entity>(Soft.Get()))
					{
						Result.Add(Entity);
					}
				}
			}
			return Result;
		}

		void ReleaseGenerated()
		{
			TSet<TSoftObjectPtr<AActor>> Unused;
			for (UPCGManagedEntities* Managed : ManagedEntities())
			{
				Managed->Release(/*bHardRelease=*/true, Unused);
			}
		}

		static verse::mesh_component* MeshComponentOf(verse::entity* Entity)
		{
			return Entity ? Entity->GetComponentByType<verse::mesh_component>() : nullptr;
		}

		/** The material the slot of the entity's mesh_component draws, or a null path. */
		static FSoftObjectPath SlotMaterialOf(verse::entity* Entity, int32 SlotIndex)
		{
			const verse::mesh_component* MeshComponent = MeshComponentOf(Entity);
			const verse::material* Material = MeshComponent ? MeshComponent->GetMaterial(SlotIndex) : nullptr;
			return Material ? Material->GetSoftObjectPath() : FSoftObjectPath();
		}

		static FVector LocalLocationOf(verse::entity* Entity)
		{
			const verse::transform_component* TransformComponent = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
			return TransformComponent ? TransformComponent->GetLocalFTransform().GetLocation() : FVector(TNumericLimits<double>::Max());
		}

		/** The entity whose local location is Location, or nullptr. */
		static verse::entity* EntityAt(TConstArrayView<verse::entity*> Entities, const FVector& Location)
		{
			for (verse::entity* Entity : Entities)
			{
				if (LocalLocationOf(Entity).Equals(Location, 0.1))
				{
					return Entity;
				}
			}
			return nullptr;
		}

		static UClass* MeshComponentClassFor(const FSoftObjectPath& MeshPath)
		{
			return FAssetComponentHelpers::FindAssetComponentChildClassForAssetPath(MeshPath.GetAssetPath()).Get();
		}

		static FAssetData AssetDataFor(const FSoftObjectPath& Path)
		{
			return IAssetRegistry::GetChecked().GetAssetByObjectPath(Path);
		}

		/** An engine mesh no loaded Verse code generated a mesh_component class for, or a null path when every candidate has one. */
		FSoftObjectPath FindMeshWithoutVerseClass()
		{
			const TCHAR* CandidatePaths[] =
			{
				TEXT("/Engine/EngineMeshes/Sphere.Sphere"),
				TEXT("/Engine/EditorMeshes/EditorCube.EditorCube"),
				TEXT("/Engine/EditorMeshes/EditorSphere.EditorSphere"),
				TEXT("/Engine/EngineMeshes/Cube.Cube")
			};
			for (const TCHAR* CandidatePath : CandidatePaths)
			{
				const FSoftObjectPath Candidate(CandidatePath);
				if (AssetDataFor(Candidate).IsValid() && !MeshComponentClassFor(Candidate))
				{
					return Candidate;
				}
			}
			AddInfo(TEXT("Skipped: every candidate engine mesh has a mesh_component class"));
			return FSoftObjectPath();
		}

		/** A param data holding Value in an attribute named after the override pin it is fed to. */
		template <typename T>
		void AddOverride(FName Label, const T& Value)
		{
			UPCGParamData* Params = NewObject<UPCGParamData>();
			FPCGMetadataAttribute<T>* Attribute = Params->Metadata->CreateAttribute<T>(Label, Value, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
			Attribute->SetValue(Params->Metadata->AddEntry(), Value);

			FPCGTaggedData& Tagged = TestData->InputData.TaggedData.Emplace_GetRef();
			Tagged.Data = Params;
			Tagged.Pin = Label;
		}
	END_DEFINE_SPEC(FPCGSpawnStaticMeshEntitiesSpec)

	void FPCGSpawnStaticMeshEntitiesSpec::Define()
	{
		BeforeEach([this]()
		{
			TestData = MakeUnique<PCGTestsCommon::FTestData>();
			GenerationWorld = PCGEntityTestHelpers::CreateTestWorld(EWorldType::Editor);
			TestData->TestPCGComponent = PCGEntityTestHelpers::CreateExecutionSource(*GenerationWorld);
			RootEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(GenerationWorld)
				.SetEntityName(FName("SpawnStaticMeshEntitiesRoot"))
				.SetInitialTransform(FTransform(FQuat::Identity, FVector(1000.0, 2000.0, 0.0))));
			UseSettings<UPCGSpawnStaticMeshEntitiesSettings>();
		});

		AfterEach([this]()
		{
			TArray<UPackage*> ExternalEntityPackages;
			for (verse::entity* Entity : GeneratedEntities())
			{
				if (Entity->IsPackageExternal())
				{
					ExternalEntityPackages.Add(Entity->GetExternalPackage());
				}
			}

			ReleaseGenerated();
			ForwardedPoints.Reset();
			RootEntity = nullptr;
			if (!ExternalEntityPackages.IsEmpty())
			{
				FText ErrorMessage;
				UPackageTools::UnloadPackages(ExternalEntityPackages, ErrorMessage, /*bUnloadDirtyPackages=*/true);
			}
			PCGEntityTestHelpers::DestroyTestWorld(GenerationWorld);
			Settings = nullptr;
			TestData.Reset();
		});

		Describe("Fixture", [this]()
		{
			// Every test that spawns relies on these classes; without them the node rightly spawns nothing.
			It("TheTestMeshesHaveAMeshComponentClass", [this]()
			{
				for (const FSoftObjectPath& MeshPath : { CubePath, SpherePath })
				{
					TestNotNull(*FString::Printf(TEXT("%s has a mesh_component class (is VerseEngineAssets enabled?)"), *MeshPath.GetAssetName()), MeshComponentClassFor(MeshPath));
				}
			});
		});

		Describe("Generation", [this]()
		{
			It("SpawnsOneMeshEntityPerPointUnderTheRootEntity", [this]()
			{
				AddPoints({ FVector(0.0), FVector(200.0, 0.0, 0.0), FVector(400.0, 0.0, 0.0) });
				SelectMeshByAttribute();
				Execute();

				TArray<verse::entity*> Entities = GeneratedEntities();
				TestEqual(TEXT("One entity per point"), Entities.Num(), 3);
				TestEqual(TEXT("The root entity owns them"), RootEntity->GetEntities().Num(), 3);
				for (verse::entity* Entity : Entities)
				{
					TestTrue(TEXT("Parented to the root entity"), Entity->GetParentNative() == RootEntity);
					TestNotNull(TEXT("Has a transform_component"), Entity->GetComponentByType<verse::transform_component>());
					const verse::mesh_component* MeshComponent = MeshComponentOf(Entity);
					TestTrue(TEXT("Has the mesh_component class of the cube"), MeshComponent != nullptr && MeshComponent->GetClass() == MeshComponentClassFor(CubePath));
					TestTrue(TEXT("Draws the cube"), MeshComponent != nullptr && FSoftObjectPath(MeshComponent->GetUEAsset()) == CubePath);
				}
			});

			It("PlacesEachEntityAtItsPointRelativeToTheRootEntity", [this]()
			{
				AddPoints({ FVector(1000.0, 2000.0, 0.0), FVector(1500.0, 2000.0, 300.0) });
				SelectMeshByAttribute();
				Execute();

				const TArray<verse::entity*> Entities = GeneratedEntities();
				TestNotNull(TEXT("Point at the root entity is at its origin"), EntityAt(Entities, FVector(0.0)));
				TestNotNull(TEXT("Other point is offset from the root entity"), EntityAt(Entities, FVector(500.0, 0.0, 300.0)));
			});

			It("UsesTheMeshComponentClassOfEachMesh", [this]()
			{
				AddPoints({ FVector(0.0) }, CubePath);
				AddPoints({ FVector(200.0, 0.0, 0.0) }, SpherePath);
				SelectMeshByAttribute();
				Execute();

				const TArray<verse::entity*> Entities = GeneratedEntities();
				const verse::mesh_component* CubeComponent = MeshComponentOf(EntityAt(Entities, FVector(-1000.0, -2000.0, 0.0)));
				const verse::mesh_component* SphereComponent = MeshComponentOf(EntityAt(Entities, FVector(-800.0, -2000.0, 0.0)));
				TestTrue(TEXT("Cube point gets the cube class"), CubeComponent != nullptr && CubeComponent->GetClass() == MeshComponentClassFor(CubePath));
				TestTrue(TEXT("Sphere point gets the sphere class"), SphereComponent != nullptr && SphereComponent->GetClass() == MeshComponentClassFor(SpherePath));
			});

			It("SimpleSelectorSpawnsItsMeshAtEveryPoint", [this]()
			{
				AddPoints({ FVector(0.0), FVector(200.0, 0.0, 0.0) }, CubePath);
				Settings->SetMeshSelector<FPCGMeshSelectorSimpleStruct>().Meshes.Add(SpherePath);
				Execute();

				const TArray<verse::entity*> Entities = GeneratedEntities();
				TestEqual(TEXT("One entity per point"), Entities.Num(), 2);
				for (verse::entity* Entity : Entities)
				{
					const verse::mesh_component* MeshComponent = MeshComponentOf(Entity);
					TestTrue(TEXT("The mesh of the selector, not the attribute of the points"), MeshComponent != nullptr && MeshComponent->GetClass() == MeshComponentClassFor(SpherePath));
				}
			});

			It("SimpleSelectorWithoutMeshesSpawnsTheMeshOfItsDescriptor", [this]()
			{
				AddPoints({ FVector(0.0), FVector(200.0, 0.0, 0.0) }, CubePath);
				FPCGMeshSelectorSimpleStruct* Selector = Settings->MeshSelector.GetMutablePtr<FPCGMeshSelectorSimpleStruct>();
				if (!TestNotNull(TEXT("A new node selects its meshes with the simple selector"), Selector))
				{
					return;
				}
				FPCGMeshEntityDescriptorWrapper* DescriptorWrapper = Selector->TemplateDescriptor.GetMutablePtr<FPCGMeshEntityDescriptorWrapper>();
				if (!TestNotNull(TEXT("Its descriptor is a mesh entity descriptor"), DescriptorWrapper))
				{
					return;
				}
				DescriptorWrapper->Descriptor.StaticMesh = TSoftObjectPtr<UStaticMesh>(SpherePath);
				Execute();

				const TArray<verse::entity*> Entities = GeneratedEntities();
				TestEqual(TEXT("One entity per point"), Entities.Num(), 2);
				for (verse::entity* Entity : Entities)
				{
					const verse::mesh_component* MeshComponent = MeshComponentOf(Entity);
					TestTrue(TEXT("The mesh of the descriptor"), MeshComponent != nullptr && MeshComponent->GetClass() == MeshComponentClassFor(SpherePath));
				}
			});

			It("AddsItsEntitiesTheSameWayWithAndWithoutInstanceDataObjects", [this]()
			{
				IConsoleVariable* IDOEnableCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("IDO.Enable"));
				if (!TestNotNull(TEXT("IDO.Enable console variable"), IDOEnableCVar))
				{
					return;
				}
				const bool bAmbientIDOEnable = IDOEnableCVar->GetBool();
				ON_SCOPE_EXIT
				{
					IDOEnableCVar->Set(bAmbientIDOEnable, ECVF_SetByConsole);
				};

				AddPoints({ FVector(0.0), FVector(200.0, 0.0, 0.0), FVector(400.0, 0.0, 0.0) });
				SelectMeshByAttribute();

				// The entities are added in one batch without instance data objects, and one by one with them. Every
				// other test only takes the path of the ambient value.
				for (const bool bIDOEnable : { false, true })
				{
					IDOEnableCVar->Set(bIDOEnable, ECVF_SetByConsole);
					Execute();

					const TArray<verse::entity*> Entities = GeneratedEntities();
					TestEqual(TEXT("One entity per point"), Entities.Num(), 3);
					TestEqual(TEXT("The root entity owns them"), RootEntity->GetEntities().Num(), 3);
					for (verse::entity* Entity : Entities)
					{
						TestTrue(TEXT("Recorded as added to the root entity"), PCGEntityTestHelpers::OwnedEntityOverrideOperation(RootEntity, Entity) == EOverriddenPropertyOperation::Add);
					}
					ReleaseGenerated();
				}
			});

			It("CleanupRemovesTheEntitiesFromTheRootEntity", [this]()
			{
				AddPoints({ FVector(0.0), FVector(200.0, 0.0, 0.0) });
				SelectMeshByAttribute();
				Execute();
				TestEqual(TEXT("Generated"), RootEntity->GetEntities().Num(), 2);

				ReleaseGenerated();
				TestEqual(TEXT("Root entity has no child left"), RootEntity->GetEntities().Num(), 0);
			});
		});

		Describe("GameWorld", [this]()
		{
			It("SpawnsMeshEntitiesThatStayInTheGameWorldAndCleanupRemovesThem", [this]()
			{
				UseGameWorld();
				UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(RootEntity, true);
				SelectMeshByAttribute();
				AddPoints({ FVector(1000.0, 2000.0, 0.0), FVector(1200.0, 2000.0, 0.0) });
				Execute();

				const TArray<verse::entity*> Entities = GeneratedEntities();
				TestEqual(TEXT("One mesh entity per point"), Entities.Num(), 2);
				TestEqual(TEXT("Every mesh entity is a child of the root entity"), RootEntity->GetEntities().Num(), 2);
				for (verse::entity* Entity : Entities)
				{
					TestTrue(TEXT("Parented to the root entity"), Entity->GetParentNative() == RootEntity);
					TestFalse(TEXT("No external package in a game world"), Entity->IsPackageExternal());
					TestTrue(TEXT("Has its mesh's mesh_component class"), MeshComponentOf(Entity) && MeshComponentOf(Entity)->GetClass() == MeshComponentClassFor(CubePath));
				}
				TestNotNull(TEXT("Placed relative to the root entity"), EntityAt(Entities, FVector(200.0, 0.0, 0.0)));

				const UStaticMesh* Cube = Cast<UStaticMesh>(CubePath.TryLoad());
				const bool bForwarded = Cube && ForwardedPoints.Num() == 1 && ForwardedPoints[0]->GetNumPoints() == 2;
				TestTrue(TEXT("The points are forwarded"), bForwarded);
				if (bForwarded)
				{
					const FBox CubeBounds = Cube->GetBoundingBox();
					TestTrue(TEXT("A forwarded point takes the bounds of its mesh"), ForwardedPoints[0]->GetConstBoundsMinValueRange()[1].Equals(CubeBounds.Min, 0.1) && ForwardedPoints[0]->GetConstBoundsMaxValueRange()[1].Equals(CubeBounds.Max, 0.1));
				}

				ReleaseGenerated();
				TestEqual(TEXT("Cleanup removes the mesh entities"), RootEntity->GetEntities().Num(), 0);
			});
		});

		Describe("TimeSlicing", [this]()
		{
			It("SpawnsOneEntityPerCallOnceTheFrameBudgetIsSpent", [this]()
			{
				AddFivePoints();
				const FSlicedRun Run = ExecuteWithEndTime(0.0);
				TestTrue(TEXT("Done"), Run.bDone);
				TestEqual(TEXT("Five calls spawned an entity"), Run.NumCallsThatSpawned, 5);
				TestEqual(TEXT("One entity per call"), Run.MaxSpawnedInOneCall, 1);
				TestEveryPointSpawnedOnce(TEXT("Sliced"));
			});

			It("SpawnsEverythingInOneCallWithinTheFrameBudget", [this]()
			{
				AddFivePoints();
				const FSlicedRun Run = ExecuteWithEndTime(TNumericLimits<double>::Max());
				TestTrue(TEXT("Done"), Run.bDone);
				TestEqual(TEXT("One call spawned every entity"), Run.NumCallsThatSpawned, 1);
				TestEveryPointSpawnedOnce(TEXT("One call"));
			});

			It("SpawnsOneEntityPerCallInAGameWorld", [this]()
			{
				UseGameWorld();
				AddFivePoints();
				const FSlicedRun Run = ExecuteWithEndTime(0.0);
				TestTrue(TEXT("Done"), Run.bDone);
				TestEqual(TEXT("Five calls spawned an entity"), Run.NumCallsThatSpawned, 5);
				TestEveryPointSpawnedOnce(TEXT("Game world"));
				for (verse::entity* Entity : GeneratedEntities())
				{
					TestFalse(TEXT("No external package in a game world"), Entity->IsPackageExternal());
				}
			});

			It("ACleanupOfTheExecutionSourceAfterACancelReleasesWhatWasSpawned", [this]()
			{
				AddFivePoints();
				const FSlicedRun Run = ExecuteWithEndTime(0.0, /*StopAfterSpawned=*/2);
				TestFalse(TEXT("Cancelled before the end"), Run.bDone);
				TestEqual(TEXT("Two entities were spawned"), RootEntity->GetEntities().Num(), 2);
				TestEqual(TEXT("Both are in the managed resource"), NumManagedEntities(), 2);

				TestData->TestPCGComponent->CleanupLocalImmediate(/*bRemoveComponents=*/true);
				TestEqual(TEXT("The cleanup removes them from the root entity"), RootEntity->GetEntities().Num(), 0);
				TestEqual(TEXT("No managed entities are left"), NumManagedEntities(), 0);
			});

			It("ATargetThatChangesBetweenSlicesReportsAnErrorAndSpawnsNoMore", [this]()
			{
				AddFivePoints();
				verse::entity* OtherRoot = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(GenerationWorld).SetEntityName(FName("SpawnStaticMeshEntitiesOtherRoot")));
				AddExpectedError(TEXT("went away or changed"), EAutomationExpectedErrorFlags::Contains, 1);
				const FSlicedRun Run = ExecuteWithEndTime(0.0, TNumericLimits<int32>::Max(), [this, OtherRoot](const FSlicedRun& Current)
				{
					if (Current.NumSpawned == 2)
					{
						Settings->RootEntity = TSoftObjectPtr<UObject>(OtherRoot);
					}
				});

				TestTrue(TEXT("Done"), Run.bDone);
				TestEqual(TEXT("The first target keeps what it got"), RootEntity->GetEntities().Num(), 2);
				TestEqual(TEXT("The new target got nothing"), OtherRoot->GetEntities().Num(), 0);
				TestEqual(TEXT("What was spawned is still managed"), NumManagedEntities(), 2);
			});

			It("RecordsEveryEntityAddedOverSeveralCallsWithInstanceDataObjects", [this]()
			{
				IConsoleVariable* IDOEnableCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("IDO.Enable"));
				if (!TestNotNull(TEXT("IDO.Enable console variable"), IDOEnableCVar))
				{
					return;
				}
				const bool bAmbientIDOEnable = IDOEnableCVar->GetBool();
				ON_SCOPE_EXIT
				{
					IDOEnableCVar->Set(bAmbientIDOEnable, ECVF_SetByConsole);
				};

				UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(RootEntity, true);
				AddFivePoints();
				for (const bool bIDOEnable : { true, false })
				{
					IDOEnableCVar->Set(bIDOEnable, ECVF_SetByConsole);
					const FSlicedRun Run = ExecuteWithEndTime(0.0);
					TestEqual(TEXT("Five calls spawned an entity"), Run.NumCallsThatSpawned, 5);
					TestEveryPointSpawnedOnce(bIDOEnable ? TEXT("IDO on") : TEXT("IDO off"));
					for (verse::entity* Entity : GeneratedEntities())
					{
						TestTrue(TEXT("Has its own package"), Entity->IsPackageExternal());
						TestTrue(TEXT("Recorded as added to the root entity"), PCGEntityTestHelpers::OwnedEntityOverrideOperation(RootEntity, Entity) == EOverriddenPropertyOperation::Add);
					}
					ReleaseGenerated();
				}
			});

			It("WarnsOncePerMeshAboutAMaterialOverrideAcrossCalls", [this]()
			{
				AddPointsWithMaterialOverrides({ FVector(0.0), FVector(200.0, 0.0, 0.0), FVector(400.0, 0.0, 0.0) }, { FSoftObjectPath(), FSoftObjectPath(), MaterialPath });
				AddExpectedError(TEXT("has no material slot 2"), EAutomationExpectedErrorFlags::Contains, 1);
				const FSlicedRun Run = ExecuteWithEndTime(0.0);
				TestEqual(TEXT("Three calls spawned an entity"), Run.NumCallsThatSpawned, 3);
				TestEqual(TEXT("Every point has an entity"), RootEntity->GetEntities().Num(), 3);
			});
		});

		Describe("Descriptor", [this]()
		{
			It("AppliesEveryDescriptorPropertyToTheMeshComponent", [this]()
			{
				AddPoints({ FVector(0.0) });
				// Every value differs from its default, so each check can only pass if the node applied it.
				FPCGMeshEntityComponentDescriptor& Descriptor = TemplateDescriptor();
				Descriptor.bCollidable = false;
				Descriptor.bQueryable = false;
				Descriptor.bVisible = false;
				Descriptor.bHiddenInGame = true;
				Descriptor.bCastShadow = false;
				Descriptor.bCastShadowAsTwoSided = true;
				Descriptor.bCastHiddenShadow = true;
				Descriptor.bAffectDynamicIndirectLighting = false;
				Descriptor.bAffectIndirectLightingWhileHidden = true;
				Descriptor.bReceivesDecals = false;
				Descriptor.TranslucencySortPriority = 7;
				Descriptor.bNeverDistanceCull = true;
				Execute();

				const TArray<verse::entity*> Entities = GeneratedEntities();
				verse::mesh_component* MeshComponent = Entities.Num() == 1 ? MeshComponentOf(Entities[0]) : nullptr;
				if (!TestNotNull(TEXT("One mesh entity"), MeshComponent))
				{
					return;
				}
				check(MeshComponent);
				TestFalse(TEXT("Collidable"), MeshComponent->IsCollidable());
				TestFalse(TEXT("Queryable"), MeshComponent->IsQueryable(Eaccessor{}));
				TestFalse(TEXT("Visible"), MeshComponent->IsVisible());
				TestTrue(TEXT("HiddenInGame"), MeshComponent->GetHiddenInGame());
				TestFalse(TEXT("CastShadow"), MeshComponent->GetCastShadow());
				TestTrue(TEXT("CastShadowAsTwoSided"), MeshComponent->GetCastShadowAsTwoSided());
				TestTrue(TEXT("CastHiddenShadow"), MeshComponent->GetCastHiddenShadow());
				TestFalse(TEXT("AffectDynamicIndirectLighting"), MeshComponent->GetAffectDynamicIndirectLighting());
				TestTrue(TEXT("AffectIndirectLightingWhileHidden"), MeshComponent->GetAffectIndirectLightingWhileHidden());
				TestFalse(TEXT("ReceivesDecals"), MeshComponent->GetReceivesDecals());
				TestEqual(TEXT("TranslucencySortPriority"), MeshComponent->GetTranslucencySortPriority(), int64(7));
				TestTrue(TEXT("NeverDistanceCull"), MeshComponent->GetNeverDistanceCull());
			});

			It("AppliesAPerPointPropertyOverrideToItsEntity", [this]()
			{
				UPCGBasePointData* Points = AddPoints({ FVector(0.0), FVector(200.0, 0.0, 0.0) });
				FPCGMetadataAttribute<bool>* ShadowAttribute = Points->Metadata->CreateAttribute<bool>(FName("CastShadow"), true, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
				TPCGValueRange<int64> MetadataEntries = Points->GetMetadataEntryValueRange();
				for (int32 Index = 0; Index < 2; ++Index)
				{
					Points->Metadata->InitializeOnSet(MetadataEntries[Index]);
					ShadowAttribute->SetValue(MetadataEntries[Index], Index == 0);
				}
				SelectMeshByAttribute();
				FPCGAttributePropertyInputSelector ShadowSelector;
				ShadowSelector.SetAttributeName(FName("CastShadow"));
				Settings->ComponentPropertyOverrides.Emplace(ShadowSelector, FString(TEXT("bCastShadow")));
				Execute();

				const TArray<verse::entity*> Entities = GeneratedEntities();
				const verse::mesh_component* Shadowed = MeshComponentOf(EntityAt(Entities, FVector(-1000.0, -2000.0, 0.0)));
				const verse::mesh_component* Unshadowed = MeshComponentOf(EntityAt(Entities, FVector(-800.0, -2000.0, 0.0)));
				TestTrue(TEXT("The point with the attribute set casts shadows"), Shadowed != nullptr && Shadowed->GetCastShadow());
				TestTrue(TEXT("The point with the attribute cleared does not"), Unshadowed != nullptr && !Unshadowed->GetCastShadow());
			});
		});

		Describe("Materials", [this]()
		{
			It("WarnsOncePerMeshAboutAnOverrideForASlotItDoesNotHave", [this]()
			{
				// One input each, so the node comes across the override twice.
				AddPointsWithMaterialOverrides({ FVector(0.0) }, { FSoftObjectPath(), FSoftObjectPath(), MaterialPath });
				AddPointsWithMaterialOverrides({ FVector(200.0, 0.0, 0.0) }, { FSoftObjectPath(), FSoftObjectPath(), MaterialPath });
				AddExpectedError(TEXT("has no material slot 2"), EAutomationExpectedErrorFlags::Contains, 1);
				Execute();

				TestEqual(TEXT("The entities are spawned all the same"), GeneratedEntities().Num(), 2);
			});

			It("LeavesOutAnOverrideItCannotSaveAndWarnsOncePerMesh", [this]()
			{
				// One input each, so the node comes across the override twice.
				AddPointsWithMaterialOverrides({ FVector(0.0) }, { MaterialPath });
				AddPointsWithMaterialOverrides({ FVector(200.0, 0.0, 0.0) }, { MaterialPath });
				AddExpectedError(TEXT("cannot be saved and was not applied"), EAutomationExpectedErrorFlags::Contains, 1);
				Execute();

				const TArray<verse::entity*> Entities = GeneratedEntities();
				TestEqual(TEXT("The entities are spawned all the same"), Entities.Num(), 2);
				for (verse::entity* Entity : Entities)
				{
					TestTrue(TEXT("Slot 0 does not draw the material of its attribute"), SlotMaterialOf(Entity, 0) != MaterialPath);
				}
			});
		});

		Describe("ExternalPackages", [this]()
		{
			It("GivesEachMeshEntityItsOwnPackageWhenTheRootEntitySavesOwnedEntitiesExternally", [this]()
			{
				UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(RootEntity, true);
				AddPoints({ FVector(0.0), FVector(200.0, 0.0, 0.0) });
				SelectMeshByAttribute();
				Execute();

				const TArray<verse::entity*> Entities = GeneratedEntities();
				TestEqual(TEXT("One entity per point"), Entities.Num(), 2);
				for (verse::entity* Entity : Entities)
				{
					TestTrue(TEXT("Parented to the root entity"), Entity->GetParentNative() == RootEntity);
					TestTrue(TEXT("Lives in its own external package"), Entity->IsPackageExternal());
				}
			});
		});

		Describe("Output", [this]()
		{
			It("ForwardsThePointsWithTheBoundsOfTheirMesh", [this]()
			{
				const TArray<FVector> Locations = { FVector(0.0), FVector(200.0, 0.0, 0.0) };
				UPCGBasePointData* InputPoints = AddPoints(Locations);
				// Smaller than any mesh, so the bounds read back below can only come from the node.
				TPCGValueRange<FVector> InputBoundsMin = InputPoints->GetBoundsMinValueRange();
				TPCGValueRange<FVector> InputBoundsMax = InputPoints->GetBoundsMaxValueRange();
				for (int32 Index = 0; Index < Locations.Num(); ++Index)
				{
					InputBoundsMin[Index] = FVector(-1.0);
					InputBoundsMax[Index] = FVector(1.0);
				}
				SelectMeshByAttribute();
				Execute();

				const UStaticMesh* Cube = Cast<UStaticMesh>(CubePath.TryLoad());
				if (!TestNotNull(TEXT("Cube mesh"), Cube) || !TestEqual(TEXT("One point data on the output pin"), ForwardedPoints.Num(), 1))
				{
					return;
				}
				const UPCGBasePointData* Points = ForwardedPoints[0].Get();
				if (!TestEqual(TEXT("Every input point is forwarded"), Points->GetNumPoints(), Locations.Num()))
				{
					return;
				}

				const FBox CubeBounds = Cube->GetBoundingBox();
				const TConstPCGValueRange<FVector> BoundsMin = Points->GetConstBoundsMinValueRange();
				const TConstPCGValueRange<FVector> BoundsMax = Points->GetConstBoundsMaxValueRange();
				for (int32 Index = 0; Index < Locations.Num(); ++Index)
				{
					TestTrue(TEXT("Forwarded point takes the bounds of its mesh"), BoundsMin[Index].Equals(CubeBounds.Min, 0.1) && BoundsMax[Index].Equals(CubeBounds.Max, 0.1));
				}
			});

			It("LeavesTheBoundsOfAPointWhoseMeshPathIsNotAMeshAlone", [this]()
			{
				// A material loads the way a mesh does, but has no mesh bounds to give.
				UPCGBasePointData* InputPoints = AddPoints({ FVector(0.0) }, MaterialPath);
				InputPoints->GetBoundsMinValueRange()[0] = FVector(-1.0);
				InputPoints->GetBoundsMaxValueRange()[0] = FVector(1.0);
				SelectMeshByAttribute();
				AddExpectedError(TEXT("Invalid loaded static mesh"), EAutomationExpectedErrorFlags::Contains, 1);
				Execute();

				TestEqual(TEXT("Nothing spawned"), RootEntity->GetEntities().Num(), 0);
				if (!TestEqual(TEXT("One point data on the output pin"), ForwardedPoints.Num(), 1))
				{
					return;
				}
				const UPCGBasePointData* Points = ForwardedPoints[0].Get();
				if (!TestEqual(TEXT("The point is forwarded"), Points->GetNumPoints(), 1))
				{
					return;
				}

				const FVector BoundsMin = Points->GetConstBoundsMinValueRange()[0];
				const FVector BoundsMax = Points->GetConstBoundsMaxValueRange()[0];
				TestTrue(TEXT("Forwarded point keeps its own bounds"), BoundsMin.Equals(FVector(-1.0)) && BoundsMax.Equals(FVector(1.0)));
			});
		});

		Describe("Errors", [this]()
		{
			It("WithoutATargetEntityReportsAnErrorAndForwardsThePoints", [this]()
			{
				Settings->RootEntity.Reset();
				UPCGBasePointData* InputPoints = AddPoints({ FVector(0.0) });
				SelectMeshByAttribute();
				AddExpectedError(TEXT("A target entity is required"), EAutomationExpectedErrorFlags::Contains, 1);
				Execute();

				TestEqual(TEXT("Nothing generated"), GeneratedEntities().Num(), 0);
				TestTrue(TEXT("The input point data is on the output pin as it came"), ForwardedPoints.Num() == 1 && ForwardedPoints[0].Get() == InputPoints);
			});

			It("UnresolvedRootEntityReportsAnErrorAndSpawnsNothing", [this]()
			{
				Settings->RootEntity = TSoftObjectPtr<UObject>(FSoftObjectPath(TEXT("/Game/PCGSpawnStaticMeshEntitiesTests/NotLoaded.NotLoaded:PersistentLevel.Entity")));
				UPCGBasePointData* InputPoints = AddPoints({ FVector(0.0) });
				SelectMeshByAttribute();
				AddExpectedError(TEXT("is not loaded or is not an entity"), EAutomationExpectedErrorFlags::Contains, 1);
				Execute();

				TestEqual(TEXT("Nothing generated"), GeneratedEntities().Num(), 0);
				TestEqual(TEXT("The entity of the fixture gained no child"), RootEntity->GetEntities().Num(), 0);
				TestTrue(TEXT("The input point data is on the output pin as it came"), ForwardedPoints.Num() == 1 && ForwardedPoints[0].Get() == InputPoints);
			});

			It("TheLevelEntityAsRootEntityReportsAnErrorAndSpawnsNothing", [this]()
			{
				verse::entity* LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(GenerationWorld->GetCurrentLevel())->GetLevelEntity();
				const int32 NumLevelEntityChildren = LevelEntity->GetEntities().Num();
				Settings->RootEntity = TSoftObjectPtr<UObject>(LevelEntity);
				AddPoints({ FVector(0.0) });
				SelectMeshByAttribute();
				AddExpectedError(TEXT("A target entity is required"), EAutomationExpectedErrorFlags::Contains, 1);
				Execute();

				TestEqual(TEXT("Nothing generated"), GeneratedEntities().Num(), 0);
				TestEqual(TEXT("The level entity gained no child"), LevelEntity->GetEntities().Num(), NumLevelEntityChildren);
			});

			It("MeshWithoutAVerseClassWarnsAndSpawnsNothing", [this]()
			{
				const FSoftObjectPath MeshWithoutVerseClassPath = FindMeshWithoutVerseClass();
				if (MeshWithoutVerseClassPath.IsNull())
				{
					return;
				}
				// One input each, so the node comes across the mesh twice and must still warn once.
				AddPoints({ FVector(0.0) }, MeshWithoutVerseClassPath);
				AddPoints({ FVector(200.0, 0.0, 0.0) }, MeshWithoutVerseClassPath);
				SelectMeshByAttribute();
				AddExpectedError(TEXT("might not have a corresponding verse class"), EAutomationExpectedErrorFlags::Contains, 1);
				Execute();

				TestEqual(TEXT("Nothing spawned"), RootEntity->GetEntities().Num(), 0);
				TestEqual(TEXT("Nothing to clean up later"), ManagedEntities().Num(), 0);
			});
		});

		Describe("MeshPicker", [this]()
		{
			It("OnlyListsMeshesWithAVerseMeshComponentClass", [this]()
			{
				TestFalse(TEXT("Keeps the Verse cube"), Settings->ShouldFilterMeshAsset(AssetDataFor(CubePath)));
				const FSoftObjectPath MeshWithoutVerseClassPath = FindMeshWithoutVerseClass();
				if (!MeshWithoutVerseClassPath.IsNull())
				{
					TestTrue(TEXT("Hides a mesh without a mesh_component class"), Settings->ShouldFilterMeshAsset(AssetDataFor(MeshWithoutVerseClassPath)));
				}
			});

			It("NamesAFilterFunctionOfTheSettingsOnEachMeshProperty", [this]()
			{
				// The pickers look the function up by name on the settings, and assert when they do not find it.
				const FProperty* MeshProperties[] =
				{
					FPCGMeshSelectorSimpleStruct::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPCGMeshSelectorSimpleStruct, Meshes)),
					FPCGMeshEntityComponentDescriptor::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPCGMeshEntityComponentDescriptor, StaticMesh))
				};
				for (const FProperty* MeshProperty : MeshProperties)
				{
					if (TestNotNull(TEXT("Mesh property"), MeshProperty))
					{
						const FString& FilterFunctionName = MeshProperty->GetMetaData(TEXT("GetAssetFilter"));
						TestNotNull(*FString::Printf(TEXT("The asset filter of %s is a function of the settings"), *MeshProperty->GetName()), Settings->FindFunction(*FilterFunctionName));
					}
				}
			});

			It("LeavesTheInstancedMeshSpawnerPickerUnfiltered", [this]()
			{
				const FSoftObjectPath MeshWithoutVerseClassPath = FindMeshWithoutVerseClass();
				if (MeshWithoutVerseClassPath.IsNull())
				{
					return;
				}
				const UPCGStaticMeshSpawnerSettings* SpawnerSettings = NewObject<UPCGStaticMeshSpawnerSettings>();
				TestFalse(TEXT("Keeps a mesh without a mesh_component class"), SpawnerSettings->ShouldFilterMeshAsset(AssetDataFor(MeshWithoutVerseClassPath)));
			});
		});

		Describe("Capabilities", [this]()
		{
			It("DeclaresEntityAccessRatherThanActorAccess", [this]()
			{
				const EPCGNodeCapabilities Capabilities = Settings->GetNodeCapabilities();
				TestTrue(TEXT("Generates artifacts"), EnumHasAnyFlags(Capabilities, EPCGNodeCapabilities::GeneratesArtifacts));
				TestTrue(TEXT("Accesses entities, so restrictions that ban entity access filter it"), EnumHasAnyFlags(Capabilities, EPCGNodeCapabilities::AccessesEntities));
				TestFalse(TEXT("Does not access actors"), EnumHasAnyFlags(Capabilities, EPCGNodeCapabilities::AccessesActors));
				TestFalse(TEXT("Not editor only: the node also spawns at runtime"), EnumHasAnyFlags(Capabilities, EPCGNodeCapabilities::EditorOnly));
				TestFalse(TEXT("The settings are not editor only"), Settings->IsEditorOnlySettings());
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
