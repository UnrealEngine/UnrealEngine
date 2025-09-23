// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAudioControlBusSystem.h"

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "Engine/EngineTypes.h"
#include "EntitySystem/BuiltInComponentTypes.h"
#include "EntitySystem/IMovieSceneTaskScheduler.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneEntitySystemTask.h"
#include "EntitySystem/MovieSceneInstanceRegistry.h"
#include "Evaluation/PreAnimatedState/MovieScenePreAnimatedObjectStorage.h"
#include "Evaluation/PreAnimatedState/MovieScenePreAnimatedStateStorage.h"
#include "Evaluation/PreAnimatedState/MovieScenePreAnimatedStorageID.inl"
#include "IAudioModulation.h"
#include "EntitySystem/MovieSceneEntitySystemRunner.h"
#include "MovieSceneTracksComponentTypes.h"
#include "MovieSceneAudioModulationComponentTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneAudioControlBusSystem)

using AudioControlBusSectionData = UE::MovieScene::AudioControlBusSectionData;

namespace UE::MovieScene
{
	enum class EPreAnimatedAudioControlBusStateType
	{
		ControlBusLifespan
	};

	template<typename BaseTraits>
	struct FPreAnimatedAudioControlBusStateTraits : BaseTraits
	{
		using KeyType = FObjectKey;
		using StorageType = EPreAnimatedAudioControlBusStateType;

		EPreAnimatedAudioControlBusStateType CachePreAnimatedValue(FObjectKey InKey)
		{
			return EPreAnimatedAudioControlBusStateType::ControlBusLifespan;
		}

		void RestorePreAnimatedValue(FObjectKey InKey, EPreAnimatedAudioControlBusStateType InStateType, const FRestoreStateParams& Params)
		{
		}
	};

	using FPreAnimatedBoundObjectAudioControlBusStateTraits = FPreAnimatedAudioControlBusStateTraits<FBoundObjectPreAnimatedStateTraits>;

	struct FPreAnimatedAudioControlBusStorage : TPreAnimatedStateStorage_ObjectTraits<FPreAnimatedBoundObjectAudioControlBusStateTraits>
	{
		static TAutoRegisterPreAnimatedStorageID<FPreAnimatedAudioControlBusStorage> StorageID;
	};
	TAutoRegisterPreAnimatedStorageID<FPreAnimatedAudioControlBusStorage> FPreAnimatedAudioControlBusStorage::StorageID;
}

namespace UE::MovieScene
{
	struct FEvaluateAudioControlBus
	{
		UMovieSceneAudioControlBusSystem* AudioSystem;
		const FInstanceRegistry* InstanceRegistry;

		FEvaluateAudioControlBus(UMovieSceneAudioControlBusSystem* InAudioSystem)
			: AudioSystem(InAudioSystem)
		{
			check(AudioSystem != nullptr);
			InstanceRegistry = AudioSystem->GetLinker()->GetInstanceRegistry();
		}

		void ForEachAllocation(
			const FEntityAllocation* Allocation,
			TRead<FMovieSceneEntityID> EntityIDs,
			TRead<FRootInstanceHandle> RootInstanceHandles,
			TRead<FInstanceHandle> InstanceHandles,
			TRead<FMovieSceneAudioControlBusComponentData> AudioDatas,
			TRead<double> BusValue) const
		{
			check(Allocation != nullptr);
			check(EntityIDs != nullptr);
			check(RootInstanceHandles != nullptr);
			check(InstanceHandles != nullptr);
			check(AudioDatas != nullptr);

			const int32 Num = Allocation->Num();

			for (int32 Index = 0; Index < Num; ++Index)
			{
				const FMovieSceneEntityID& EntityID = EntityIDs[Index];
				const FRootInstanceHandle& RootInstanceHandle = RootInstanceHandles[Index];
				const FInstanceHandle& InstanceHandle = InstanceHandles[Index];

				const FSequenceInstance& Instance = InstanceRegistry->GetInstance(InstanceHandle);

				double BusValueData = BusValue[Index];

				Evaluate(EntityID, AudioDatas[Index], Instance, RootInstanceHandle, BusValueData);
			}
		}

	private:

		void Evaluate(
			const FMovieSceneEntityID& EntityID,
			const FMovieSceneAudioControlBusComponentData& AudioData,
			const FSequenceInstance& Instance,
			const FRootInstanceHandle& RootInstanceHandle,
			double BusValue) const
		{
			UMovieSceneAudioControlBusSection* AudioSection = AudioData.Section;
			if (!ensureMsgf(AudioSection, TEXT("No valid control bus section found in control bus track component data!")))
			{
				return;
			}

			FInstanceHandle InstanceHandle(Instance.GetInstanceHandle());
			FObjectKey SectionKey(AudioSection);

			// Grab the cached modulator
			const AudioControlBusSectionData* EvaluationData = AudioSystem->GetAudioControlBusComponentEvaluationData(SectionKey);

			check(AudioData.Section->MixBus);

			FString MixBusID = FString::Printf(TEXT("%s_%d"), *AudioData.Section->MixBus.GetFName().ToString(), Instance.GetSequenceID().GetInternalValue());

			const UObject* PlaybackContext = Instance.GetSharedPlaybackState()->GetPlaybackContext();
			check(PlaybackContext);
			const UWorld* World = PlaybackContext ? PlaybackContext->GetWorld() : nullptr;
			check(World);

			// If no cached value exists, we need to initialize and put it in pre animated storage so it gets cleared correctly when sequence ends
			if (!EvaluationData)
			{
				EvaluationData = AudioSystem->AddAudioControlBusComponentEvaluationData(InstanceHandle, AudioSection, AudioData.Section->MixBus, FName(*MixBusID));

				AudioSystem->PreAnimatedStorage->BeginTrackingEntity(EntityID, true, RootInstanceHandle, AudioData.Section->MixBus);
				AudioSystem->PreAnimatedStorage->CachePreAnimatedValue(
					FCachePreAnimatedValueParams(), AudioData.Section->MixBus,
					[](FObjectKey InKey) { return EPreAnimatedAudioControlBusStateType::ControlBusLifespan; });

				check(AudioSystem->ModulationManager);
				AudioSystem->ModulationManager->CreateNewSequencerBusMix(World, FName(*MixBusID), {AudioData.Section->MixBus}, BusValue);
			}

			check(EvaluationData);

			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			if (ensure(DeviceManager))
			{
				const FAudioDevice* AudioDevice = World->GetAudioDevice().GetAudioDevice();
				if (ensure(AudioDevice))
				{
					if (AudioDevice->IsModulationPluginEnabled())
					{
						if (IAudioModulationManager* Modulation = AudioDevice->ModulationInterface.Get())
						{
							Modulation->UpdateMixByModulator(World, FName(*MixBusID), *AudioData.Section->MixBus, BusValue);
						}
					}
				}
			}
		}
	};
}

UMovieSceneAudioControlBusSystem::UMovieSceneAudioControlBusSystem(const FObjectInitializer& ObjInit)
	: UMovieSceneEntitySystem(ObjInit)
{
	using namespace UE::MovieScene;

	RelevantComponent = FMovieSceneAudioModulationComponentTypes::Get()->AudioControlBus;
	Phase = ESystemPhase::Scheduling;

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		const FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
		constexpr int FloatChannelCount = 9;

		for (int32 Index = 0; Index < FloatChannelCount; ++Index)
		{
			DefineComponentConsumer(GetClass(), BuiltInComponents->DoubleResult[Index]);
		}
	}
}

void UMovieSceneAudioControlBusSystem::OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler)
{
	using namespace UE::MovieScene;

	const FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	const FMovieSceneAudioModulationComponentTypes* TrackComponents = FMovieSceneAudioModulationComponentTypes::Get();

	// Evaluate the control bus during play using the first double result value from the float channel
	FTaskID EvaluateAudioTask = FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(BuiltInComponents->RootInstanceHandle)
		.Read(BuiltInComponents->InstanceHandle)
		.Read(TrackComponents->AudioControlBus)
		.Read(BuiltInComponents->DoubleResult[0]) // Bus Value
		.SetDesiredThread(Linker->EntityManager.GetGatherThread())
		.Schedule_PerAllocation<FEvaluateAudioControlBus>(&Linker->EntityManager, TaskScheduler, this);
}

void UMovieSceneAudioControlBusSystem::OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents)
{
	using namespace UE::MovieScene;

	const FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	const FMovieSceneAudioModulationComponentTypes* TrackComponents = FMovieSceneAudioModulationComponentTypes::Get();

	FSystemTaskPrerequisites Prereqs;

	// Evaluate the control bus during play using the first double result value from the float channel
	FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(BuiltInComponents->RootInstanceHandle)
		.Read(BuiltInComponents->InstanceHandle)
		.Read(TrackComponents->AudioControlBus)
		.Read(BuiltInComponents->DoubleResult[0]) // Bus Value
		.SetDesiredThread(Linker->EntityManager.GetGatherThread())
		.template Dispatch_PerAllocation<FEvaluateAudioControlBus>(&Linker->EntityManager, Prereqs, &Subsequents, this);
}

void UMovieSceneAudioControlBusSystem::OnLink()
{
	using namespace UE::MovieScene;

	PreAnimatedStorage = Linker->PreAnimatedState.GetOrCreateStorage<FPreAnimatedAudioControlBusStorage>();

	// Get the modulation manager and create a mix for our sequence
	FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
	if (ensure(DeviceManager))
	{
		const FAudioDevice* AudioDevice = DeviceManager->GetActiveAudioDevice().GetAudioDevice();
		if (ensure(AudioDevice))
		{
			if (AudioDevice->IsModulationPluginEnabled())
			{
				if (IAudioModulationManager* Modulation = AudioDevice->ModulationInterface.Get())
				{
					ModulationManager = Modulation;
					check(ModulationManager);
				}
			}
		}
	}
}

void UMovieSceneAudioControlBusSystem::OnUnlink()
{
	ClearBusMixes();
}

void UMovieSceneAudioControlBusSystem::ClearBusMixes()
{
	if (ModulationManager)
	{
		for (const TPair<FObjectKey, AudioControlBusSectionData>& Modulator : ModulatorsByObjectKey)
		{
			ModulationManager->ClearSequencerBusMix(Modulator.Value.ControlBusMixName);
		}
	}

	ModulatorsByObjectKey.Reset();
	ModulationManager = nullptr;
}

const AudioControlBusSectionData* UMovieSceneAudioControlBusSystem::GetAudioControlBusComponentEvaluationData(const FObjectKey SectionKey) const
{
	const AudioControlBusSectionData* data = ModulatorsByObjectKey.Find(SectionKey);

	return data;
}

AudioControlBusSectionData* UMovieSceneAudioControlBusSystem::AddAudioControlBusComponentEvaluationData(FInstanceHandle InstanceHandle, FObjectKey SectionKey, USoundModulatorBase* SectionData, FName ID)
{
	using namespace UE::MovieScene;
	check(SectionData != nullptr);

	AudioControlBusSectionData NewData = AudioControlBusSectionData(SectionData, ID);

	return &ModulatorsByObjectKey.Add(SectionKey, NewData);
}
