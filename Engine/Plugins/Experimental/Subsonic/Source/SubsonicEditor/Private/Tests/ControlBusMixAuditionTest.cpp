// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioDeviceManager.h"
#include "AudioModulation.h"
#include "CQTest.h"
#include "Editor.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "SoundControlBus.h"
#include "SoundControlBusMix.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicPreviewScene.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"


namespace UE::Subsonic::Editor::Test
{
	namespace ControlBusMixAuditionTestPrivate
	{
		const FName DuckEventName = "Duck";
		const FName UnduckEventName = "Unduck";

		// Unique per test, so another executor's mix on a shared device never reads as this test's.
		FName MakeUniqueMixName()
		{
			return FName(*FString::Printf(TEXT("InstancedDuck_%s"), *FGuid::NewGuid().ToString()));
		}

		// Adds a public event holding one ActionType, constructed through reflection because the action's virtuals are
		// not exported.
		template <typename ActionType>
		void AddMixEvent(USubsonicEventCollection& Collection, FName EventName, TFunctionRef<void(ActionType&)> Configure)
		{
			Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetMutableDefinition();
			Core::FSubsonicEvent* Event = Definition.AddEvent(EventName);
			if (!Event)
			{
				return;
			}
			Event->SetAccess(ESubsonicMemberAccess::Public);

			const Core::FEventHandle EventHandle = { .Collection = Collection.GetHandle(), .EventName = EventName };
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle);
			if (!ActionDefinition)
			{
				return;
			}

			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(ActionType::StaticStruct());
			Configure(*Action.GetMutablePtr<ActionType>());
			ActionDefinition->SetAction(MoveTemp(Action));
		}

		template <typename ActionType>
		void AddAssetMixEvent(USubsonicEventCollection& Collection, FName EventName, USoundControlBusMix& Mix)
		{
			AddMixEvent<ActionType>(Collection, EventName, [&Mix](ActionType& Action)
			{
				Action.MixSource.template GetMutablePtr<FControlBusMixSource_Asset>()->Mix = &Mix;
			});
		}

		template <typename ActionType>
		void AddInstancedMixEvent(USubsonicEventCollection& Collection, FName EventName, FName MixName, USoundControlBusMix* Mix)
		{
			AddMixEvent<ActionType>(Collection, EventName, [MixName, Mix](ActionType& Action)
			{
				Action.MixSource.InitializeAsScriptStruct(FControlBusMixSource_Instanced::StaticStruct());
				Action.MixSource.template GetMutablePtr<FControlBusMixSource_Instanced>()->Mix = Mix;
				Action.SetMixHandleName(MixName);
			});
		}

		// Both mix events, as separate events, the way an audition fires them one at a time.
		USubsonicEventCollection* MakeAssetCollection(USoundControlBusMix& Mix)
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			AddAssetMixEvent<FSubsonicEventAction_ControlBusMixActivate>(*Collection, DuckEventName, Mix);
			AddAssetMixEvent<FSubsonicEventAction_ControlBusMixDeactivate>(*Collection, UnduckEventName, Mix);
			return Collection;
		}

		USubsonicEventCollection* MakeInstancedCollection(FName MixName, double Duration)
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			USoundControlBusMix* Mix = NewObject<USoundControlBusMix>(Collection, NAME_None, RF_Transactional);
			Mix->Duration = Duration;
			Mix->MixStages.Add(FSoundControlBusMixStage(NewObject<USoundControlBus>(GetTransientPackage()), 0.25f));
			AddInstancedMixEvent<FSubsonicEventAction_ControlBusMixActivate>(*Collection, DuckEventName, MixName, Mix);
			AddInstancedMixEvent<FSubsonicEventAction_ControlBusMixDeactivate>(*Collection, UnduckEventName, MixName, nullptr);
			return Collection;
		}

		USoundControlBusMix* GetDefinition(const USubsonicEventCollection& Collection)
		{
			const Core::FSubsonicEvent* Event = Collection.GetDefinition().FindEvent(DuckEventName);
			const FSubsonicEventAction_ControlBusMixActivate* Activate = Event ? Event->GetActionCollection()[0].GetAction().GetPtr<FSubsonicEventAction_ControlBusMixActivate>() : nullptr;
			return Activate ? Activate->GetMix() : nullptr;
		}

		// Whether the scene's device serves only the preview world, as audition reset requires.
		bool IsDeviceExclusive(const FSubsonicPreviewScene& Scene)
		{
			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			if (!DeviceManager || Scene.GetAudioDeviceId() == DeviceManager->GetMainAudioDeviceID())
			{
				return false;
			}

			return DeviceManager->GetWorldsUsingAudioDevice(Scene.GetAudioDeviceId()).Num() == 1;
		}
	} // namespace ControlBusMixAuditionTestPrivate

	TEST_CLASS_WITH_FLAGS(ControlBusMixAuditionTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(MixEventsDriveTheAuditionDevice)
		{
			using namespace ControlBusMixAuditionTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));

			const TSharedRef<FSubsonicPreviewScene> Scene = MakeShared<FSubsonicPreviewScene>();
			AudioModulation::FAudioModulationManager* Modulation = ControlBusMixAction::FindModulationManager(Scene->GetAudioDeviceId());
			if (!Scene->GetAudioDevice() || !Modulation)
			{
				TestRunner->AddInfo(TEXT("Skipped: no audio device with modulation (e.g. -nosound)."));
				return;
			}

			const TStrongObjectPtr<USoundControlBusMix> Mix(NewObject<USoundControlBusMix>(GetTransientPackage()));
			const TStrongObjectPtr<USubsonicEventCollection> Collection(MakeAssetCollection(*Mix));
			const TStrongObjectPtr<USubsonicEventCollectionExecutor> Executor(USubsonicEventCollectionExecutor::Create(*Scene->GetEmitterActor(), "ControlBusMixAuditionTest", *Collection, Scene->GetAudioDeviceId()));
			ASSERT_THAT(IsNotNull(Executor.Get()));
			ON_SCOPE_EXIT
			{
				Executor->Unregister();
				Modulation->DeactivateBusMix(*Mix);
			};

			const Core::FSubsonicExecutor& PreviewExecutor = Executor->GetExecutor();
			ASSERT_THAT(IsTrue(PreviewExecutor.ExecuteEvent(DuckEventName, { })));
			ASSERT_THAT(IsTrue(Modulation->IsBusMixActive(*Mix)));

			ASSERT_THAT(IsTrue(PreviewExecutor.ExecuteEvent(UnduckEventName, { })));
			ASSERT_THAT(IsFalse(Modulation->IsBusMixActive(*Mix)));

			// Stopping an audition resets its device, which ends a mix that would otherwise last until deactivated.
			ASSERT_THAT(IsTrue(PreviewExecutor.ExecuteEvent(DuckEventName, { })));
			ASSERT_THAT(IsTrue(Modulation->IsBusMixActive(*Mix)));
			if (IsDeviceExclusive(*Scene))
			{
				Scene->ResetAudioState();
				ASSERT_THAT(IsFalse(Modulation->IsBusMixActive(*Mix)));
			}
		}
	};

	TEST_CLASS_WITH_FLAGS(ControlBusMixInstancedAuditionTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(EachExecutorRunsItsOwnInstancedMix)
		{
			using namespace ControlBusMixAuditionTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));

			const TSharedRef<FSubsonicPreviewScene> Scene = MakeShared<FSubsonicPreviewScene>();
			AudioModulation::FAudioModulationManager* Modulation = ControlBusMixAction::FindModulationManager(Scene->GetAudioDeviceId());
			if (!Scene->GetAudioDevice() || !Modulation)
			{
				TestRunner->AddInfo(TEXT("Skipped: no audio device with modulation (e.g. -nosound)."));
				return;
			}

			const ::Audio::FDeviceId DeviceId = Scene->GetAudioDeviceId();
			const FName MixName = MakeUniqueMixName();
			const TStrongObjectPtr<USubsonicEventCollection> Collection(MakeInstancedCollection(MixName, -1.0));
			const TStrongObjectPtr<USubsonicEventCollectionExecutor> First(USubsonicEventCollectionExecutor::Create(*Scene->GetEmitterActor(), "InstancedMixFirst", *Collection, DeviceId));
			const TStrongObjectPtr<USubsonicEventCollectionExecutor> Second(USubsonicEventCollectionExecutor::Create(*Scene->GetEmitterActor(), "InstancedMixSecond", *Collection, DeviceId));
			ASSERT_THAT(IsNotNull(First.Get()));
			ASSERT_THAT(IsNotNull(Second.Get()));
			ON_SCOPE_EXIT
			{
				First->Unregister();
				Second->Unregister();
			};

			ASSERT_THAT(IsTrue(First->GetExecutor().ExecuteEvent(DuckEventName, { })));
			ASSERT_THAT(IsTrue(ControlBusMixAction::IsInstancedMixActive(DeviceId, MixName)));

			// The executor runs a copy, never the definition.
			const USoundControlBusMix* Definition = GetDefinition(*Collection);
			ASSERT_THAT(IsNotNull(Definition));
			ASSERT_THAT(IsFalse(Modulation->IsBusMixActive(*Definition)));

			// One executor's Deactivate leaves the other's copy running.
			ASSERT_THAT(IsTrue(Second->GetExecutor().ExecuteEvent(DuckEventName, { })));
			ASSERT_THAT(IsTrue(First->GetExecutor().ExecuteEvent(UnduckEventName, { })));
			ASSERT_THAT(IsTrue(ControlBusMixAction::IsInstancedMixActive(DeviceId, MixName)));

			// Unregistering ends the executor's copy.
			Second->Unregister();
			ASSERT_THAT(IsFalse(ControlBusMixAction::IsInstancedMixActive(DeviceId, MixName)));

		}

		// Covers the active indicator, which times a mix on the game thread; modulation stops the proxy on the audio thread.
		TEST_METHOD(ATimedInstancedMixStopsReadingActiveAfterItsDuration)
		{
			using namespace ControlBusMixAuditionTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));

			const TSharedRef<FSubsonicPreviewScene> Scene = MakeShared<FSubsonicPreviewScene>();
			if (!Scene->GetAudioDevice() || !ControlBusMixAction::FindModulationManager(Scene->GetAudioDeviceId()))
			{
				TestRunner->AddInfo(TEXT("Skipped: no audio device with modulation (e.g. -nosound)."));
				return;
			}

			const ::Audio::FDeviceId DeviceId = Scene->GetAudioDeviceId();
			constexpr double DurationSeconds = 0.05;
			const FName MixName = MakeUniqueMixName();
			const TStrongObjectPtr<USubsonicEventCollection> Collection(MakeInstancedCollection(MixName, DurationSeconds));
			const TStrongObjectPtr<USubsonicEventCollectionExecutor> Executor(USubsonicEventCollectionExecutor::Create(*Scene->GetEmitterActor(), "InstancedMixTimed", *Collection, DeviceId));
			ASSERT_THAT(IsNotNull(Executor.Get()));
			ON_SCOPE_EXIT
			{
				Executor->Unregister();
			};

			ASSERT_THAT(IsTrue(Executor->GetExecutor().ExecuteEvent(DuckEventName, { })));
			ASSERT_THAT(IsTrue(ControlBusMixAction::IsInstancedMixActive(DeviceId, MixName)));

			FPlatformProcess::Sleep(static_cast<float>(DurationSeconds * 2.0));
			ASSERT_THAT(IsFalse(ControlBusMixAction::IsInstancedMixActive(DeviceId, MixName)));
		}
	};
} // namespace UE::Subsonic::Editor::Test
