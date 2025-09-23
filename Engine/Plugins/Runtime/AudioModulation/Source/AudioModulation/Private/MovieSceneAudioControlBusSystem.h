// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "CoreTypes.h"
#include "EntitySystem/MovieSceneEntityIDs.h"
#include "EntitySystem/MovieSceneEntitySystem.h"
#include "EntitySystem/MovieSceneSequenceInstanceHandle.h"
#include "MovieSceneTracksComponentTypes.h"
#include "UObject/ObjectMacros.h"
#include "IAudioModulation.h"

#include "MovieSceneAudioControlBusSystem.generated.h"

namespace UE::MovieScene
{
	struct FPreAnimatedAudioControlBusStorage;

	struct AudioControlBusSectionData
	{
		TObjectPtr<USoundModulatorBase> ControlBus;
		FName ControlBusMixName;
	};
}

UCLASS()
class UMovieSceneAudioControlBusSystem : public UMovieSceneEntitySystem
{
	GENERATED_BODY()

public:
	using FInstanceHandle = UE::MovieScene::FInstanceHandle;
	UMovieSceneAudioControlBusSystem(const FObjectInitializer& ObjInit);

	virtual void OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler) override;
	virtual void OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents) override;

	virtual void OnLink() override;
	virtual void OnUnlink() override;

	void ClearBusMixes();

	using AudioControlBusSectionData = UE::MovieScene::AudioControlBusSectionData;

	const AudioControlBusSectionData* GetAudioControlBusComponentEvaluationData(const FObjectKey SectionKey) const;
	AudioControlBusSectionData* AddAudioControlBusComponentEvaluationData(FInstanceHandle InstanceHandle, FObjectKey SectionKey, USoundModulatorBase* SectionData, FName ID);

	IAudioModulationManager* ModulationManager = nullptr;
	TArray<USoundModulatorBase*> Modulators;

	/** Pre-animated state */
	TSharedPtr<UE::MovieScene::FPreAnimatedAudioControlBusStorage> PreAnimatedStorage;

	TMap<FObjectKey, AudioControlBusSectionData> ModulatorsByObjectKey;
};