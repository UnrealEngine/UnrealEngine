// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Engine/World.h"
#include "InstancedActorsData.h"
#include "InstancedActorsManager.h"
#include "InstancedActorsModifierVolumeTestTypes.h"
#include "InstancedActorsSettingsTypes.h"
#include "InstancedActorsSubsystem.h"
#include "InstancedActorsTypes.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::RefreshSettings
{
	/** A game world holding one manager with instance data for the test mesh actor, before BeginPlay. */
	struct FWorldWithInstanceData
	{
		~FWorldWithInstanceData()
		{
			Destroy();
		}

		bool Create()
		{
			if (!Wrapper.CreateTestWorld(EWorldType::Game) || Wrapper.GetTestWorld() == nullptr)
			{
				return false;
			}
			Subsystem = Wrapper.GetTestWorld()->GetSubsystem<UInstancedActorsSubsystem>();
			AInstancedActorsManager* Manager = Wrapper.GetTestWorld()->SpawnActor<AInstancedActorsManager>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (Subsystem == nullptr || Manager == nullptr)
			{
				return false;
			}
			Data = &Manager->GetOrCreateActorInstanceData(AInstancedActorsModifierVolumeTestMeshActor::StaticClass(), FInstancedActorsTagSet()
				, /*bCreateEditorPreviewISMCs*/false);
			Data->AddInstance(FTransform::Identity, /*bWorldSpace*/true);
			return true;
		}

		void Destroy()
		{
			if (Wrapper.GetTestWorld() != nullptr)
			{
				Wrapper.DestroyTestWorld(/*bForceGarbageCollect*/false);
			}
			Subsystem = nullptr;
			Data = nullptr;
		}

		const FInstancedActorsSettings* HeldSettings() const
		{
			return Data->GetSettingsPtr<FInstancedActorsSettings>();
		}

		/** True when Data holds the settings From has cached for Data's class, which From's last refresh compiled. */
		bool HoldsSettingsOf(UInstancedActorsSubsystem& From) const
		{
			const FInstancedActorsSettings* Held = HeldSettings();
			return Held != nullptr && Held == From.GetOrCompileSettingsForActorClass(Data->ActorClass).GetPtr<FInstancedActorsSettings>();
		}

		FTestWorldWrapper Wrapper;
		UInstancedActorsSubsystem* Subsystem = nullptr;
		UInstancedActorsData* Data = nullptr;
	};

	/**
	 * Every live subsystem handles IA.RefreshSettings: each refreshes its own world's data with its own settings, and a subsystem that
	 * deinitializes leaves the others bound.
	 */
	struct FEachSubsystemRefreshesItsOwnWorld : public FAITestBase
	{
		virtual bool InstantTest() override
		{
			// Survivor first, so Departing initializes last and is the one a single shared callback would belong to
			FWorldWithInstanceData Survivor;
			FWorldWithInstanceData Departing;
			AITEST_TRUE("Survivor world created", Survivor.Create());
			AITEST_TRUE("Departing world created", Departing.Create());

			FTestConsoleVariable RefreshSettings(TEXT("IA.RefreshSettings"));
			RefreshSettings.Set(TEXT("1"));
			AITEST_TRUE("Survivor's data holds its own subsystem's settings", Survivor.HoldsSettingsOf(*Survivor.Subsystem));
			AITEST_TRUE("Departing world's data holds its own subsystem's settings", Departing.HoldsSettingsOf(*Departing.Subsystem));

			const FInstancedActorsSettings* const SurvivorSettingsBefore = Survivor.HeldSettings();
			Departing.Destroy();

			RefreshSettings.Set(TEXT("2"));
			AITEST_TRUE("Survivor's data refreshed after the other subsystem deinitialized", Survivor.HeldSettings() != SurvivorSettingsBefore);
			AITEST_TRUE("Survivor's data holds its own subsystem's fresh settings", Survivor.HoldsSettingsOf(*Survivor.Subsystem));
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FEachSubsystemRefreshesItsOwnWorld, "System.Mass.InstancedActors.RefreshSettings.EachSubsystemRefreshesItsOwnWorld")

} // namespace UE::InstancedActorsTestSuite::RefreshSettings

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
