// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Engine/World.h"
#include "InstancedActorsData.h"
#include "InstancedActorsManager.h"
#include "InstancedActorsModifierVolumeTestTypes.h"
#include "InstancedActorsSettings.h"
#include "InstancedActorsVisualizationTrait.h"
#include "MassStationaryDistanceVisualizationTrait.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::VisualizationTraitClass
{
	constexpr const TCHAR* UnsupportedClassText
		= TEXT("StationaryVisualizationTraitClass is MassStationaryDistanceVisualizationTrait, which is not UInstancedActorsVisualizationTrait");

	/**
	 * A game world with two managers holding one instance each, played with StationaryVisualizationTraitClass set the way the settings panel
	 * sets it. Restores the setting on tear down.
	 */
	struct FVisualizationTraitClassTestBase : public FAITestBase
	{
		FTestWorldWrapper WorldWrapper;
		FTestConsoleVariable DeferSpawnEntities;
		// strong: the test replaces the setting holding this class, and TearDown collects garbage before restoring it
		TStrongObjectPtr<UClass> SavedTraitClass;
		// the test world keeps the managers and their instance data alive until TearDown destroys it
		TArray<AInstancedActorsManager*> Managers;
		TArray<UInstancedActorsData*> InstanceDatas;

		FVisualizationTraitClassTestBase()
			: DeferSpawnEntities(TEXT("IA.DeferSpawnEntities"))
		{
		}

		// the settings panel's path: DefaultConfig edited, then PostEditChangeProperty recompiles the active config
		static void SetTraitClass(TSubclassOf<UMassStationaryDistanceVisualizationTrait> TraitClass)
		{
			UInstancedActorsProjectSettings* Settings = GetMutableDefault<UInstancedActorsProjectSettings>();
			Settings->DefaultConfig.StationaryVisualizationTraitClass = TraitClass;
			FProperty* DefaultConfigProperty = FindFProperty<FProperty>(UInstancedActorsProjectSettings::StaticClass()
				, GET_MEMBER_NAME_CHECKED(UInstancedActorsProjectSettings, DefaultConfig));
			FPropertyChangedEvent ChangedEvent(DefaultConfigProperty, EPropertyChangeType::ValueSet);
			static_cast<UObject*>(Settings)->PostEditChangeProperty(ChangedEvent);
		}

		virtual bool SetUp() override
		{
			// the test drives no subsystem tick, so managers spawn entities inside BeginPlay
			DeferSpawnEntities.Set(TEXT("0"));
			SavedTraitClass.Reset(GetDefault<UInstancedActorsProjectSettings>()->DefaultConfig.StationaryVisualizationTraitClass.Get());
			return WorldWrapper.CreateTestWorld(EWorldType::Game) && !WorldWrapper.HasFailed();
		}

		virtual void TearDown() override
		{
			if (WorldWrapper.GetTestWorld() != nullptr)
			{
				WorldWrapper.DestroyTestWorld(/*bForceGarbageCollect*/true);
			}
			SetTraitClass(SavedTraitClass.Get());
			WorldWrapper.ForwardErrorMessages(&GetTestRunner());
			FAITestBase::TearDown();
		}

		bool SpawnManagersAndPlay(TSubclassOf<UMassStationaryDistanceVisualizationTrait> TraitClass)
		{
			SetTraitClass(TraitClass);
			if (GET_INSTANCEDACTORS_CONFIG_VALUE(GetStationaryVisualizationTraitClass()) != TraitClass)
			{
				GetTestRunner().AddError(TEXT("A registered config override hides DefaultConfig.StationaryVisualizationTraitClass"));
				return false;
			}

			for (const FVector& Location : { FVector::ZeroVector, FVector(100000.0, 0.0, 0.0) })
			{
				AInstancedActorsManager* Manager = WorldWrapper.GetTestWorld()->SpawnActor<AInstancedActorsManager>(Location, FRotator::ZeroRotator);
				if (Manager == nullptr)
				{
					GetTestRunner().AddError(TEXT("Failed to spawn an AInstancedActorsManager"));
					return false;
				}
				UInstancedActorsData& InstanceData = Manager->GetOrCreateActorInstanceData(
					AInstancedActorsModifierVolumeTestMeshActor::StaticClass(), FInstancedActorsTagSet(), /*bCreateEditorPreviewISMCs*/false);
				InstanceData.AddInstance(FTransform(Location), /*bWorldSpace*/true);
				Managers.Add(Manager);
				InstanceDatas.Add(&InstanceData);
			}
			return WorldWrapper.BeginPlayInTestWorld() && !WorldWrapper.HasFailed();
		}

		/** Whether a query around the manager's location, where its only instance was placed, finds that instance. */
		static bool HasInstanceAtManager(const AInstancedActorsManager& Manager)
		{
			constexpr double InstanceLocationTolerance = 50.0;
			return Manager.HasInstancesOfClass(FBox::BuildAABB(Manager.GetActorLocation(), FVector(InstanceLocationTolerance))
				, AInstancedActorsModifierVolumeTestMeshActor::StaticClass());
		}
	};

	/** The base visualization trait class spawns no entities, keeps the instances, reports once for the world, and lets the world play and tear down. */
	struct FUnsupportedClassSpawnsNothing : public FVisualizationTraitClassTestBase
	{
		virtual bool InstantTest() override
		{
			GetTestRunner().AddExpectedErrorPlain(UnsupportedClassText, EAutomationExpectedErrorFlags::Contains, 1);
			AITEST_TRUE("World begun play", SpawnManagersAndPlay(UMassStationaryDistanceVisualizationTrait::StaticClass()));
			// re-arms the GetBulkLOD ensure, which an earlier test may already have fired, so a missing shared fragment fails this test
			ResetEnsureState();
			for (int32 Index = 0; Index < Managers.Num(); ++Index)
			{
				AITEST_TRUE("Manager registered", Managers[Index]->GetManagerHandle().IsValid());
				AITEST_FALSE("No entities", InstanceDatas[Index]->HasSpawnedEntities());
				AITEST_EQUAL("Instance kept as source data", InstanceDatas[Index]->GetNumInstances(), 1);
				AITEST_EQUAL("Valid instance kept", Managers[Index]->GetNumValidInstances(), 1);
				AITEST_FALSE("Refused instances are not queried", HasInstanceAtManager(*Managers[Index]));
			}
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FUnsupportedClassSpawnsNothing, "System.Mass.InstancedActors.VisualizationTraitClass.UnsupportedClassSpawnsNothing")

	/** Instances kept under the base class spawn at their placed world locations once the instance data is respawned with the default class. */
	struct FKeptInstancesRespawnWithSupportedClass : public FVisualizationTraitClassTestBase
	{
		// Initialize checks that Deinitialize released the exemplar actor, which it skips when this is 0
		FTestConsoleVariable ReleaseExemplarActors{TEXT("IA.EnableReleasingEntityTemplatesAndExemplarActors")};

		virtual bool InstantTest() override
		{
			ReleaseExemplarActors.Set(TEXT("1"));
			GetTestRunner().AddExpectedErrorPlain(UnsupportedClassText, EAutomationExpectedErrorFlags::Contains, 1);
			AITEST_TRUE("World begun play", SpawnManagersAndPlay(UMassStationaryDistanceVisualizationTrait::StaticClass()));
			SetTraitClass(UInstancedActorsVisualizationTrait::StaticClass());
			for (int32 Index = 0; Index < Managers.Num(); ++Index)
			{
				UInstancedActorsData& InstanceData = *InstanceDatas[Index];
				AITEST_FALSE("Spawn skipped", InstanceData.HasSpawnedEntities());
				InstanceData.DespawnEntities();
				InstanceData.Deinitialize();
				InstanceData.Initialize();
				InstanceData.SpawnEntities();
				AITEST_TRUE("Entities spawned", InstanceData.HasSpawnedEntities());
				AITEST_EQUAL("Live instances", Managers[Index]->GetNumValidInstances(), 1);
				AITEST_TRUE("Instance at its placed location", HasInstanceAtManager(*Managers[Index]));
			}
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FKeptInstancesRespawnWithSupportedClass
		, "System.Mass.InstancedActors.VisualizationTraitClass.KeptInstancesRespawnWithSupportedClass")

	/** The same world with the default class spawns its entities, so FUnsupportedClassSpawnsNothing does not pass on a fixture that never spawns. */
	struct FSupportedClassSpawns : public FVisualizationTraitClassTestBase
	{
		virtual bool InstantTest() override
		{
			AITEST_TRUE("World begun play", SpawnManagersAndPlay(UInstancedActorsVisualizationTrait::StaticClass()));
			for (int32 Index = 0; Index < Managers.Num(); ++Index)
			{
				AITEST_TRUE("Entities spawned", InstanceDatas[Index]->HasSpawnedEntities());
				AITEST_EQUAL("Live instances", Managers[Index]->GetNumValidInstances(), 1);
			}
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSupportedClassSpawns, "System.Mass.InstancedActors.VisualizationTraitClass.SupportedClassSpawns")
} // namespace UE::InstancedActorsTestSuite::VisualizationTraitClass

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
