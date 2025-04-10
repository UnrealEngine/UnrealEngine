// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Bindings/MovieSceneSpawnableActorBinding.h"
#include "MovieSceneSpawnableVCamBinding.generated.h"

namespace UE::TakeRecorderSources{ struct FCanRecordArgs; }

/**
 * Allows the AVCamBaseActor to be recorded as ACineCameraActor instead.
 *
 * This allows users to record a VCam actor using Take Recorder and disable the VCam plugin afterwards while still being able to use the recorded
 * sequences without missing classes.
 */
UCLASS()
class VIRTUALCAMERA_API UMovieSceneSpawnableVCamBinding : public UMovieSceneSpawnableActorBinding
{
	GENERATED_BODY()
public:

#if WITH_EDITOR
	/** Used by ITakeRecorderSourcesModule::RegisterCanRecordDelegate. If a VCam is set to record as ACineCameraActor, this will skip any additional components, such as VCam and the input component. */
	static bool CanRecordComponent(const UE::TakeRecorderSources::FCanRecordArgs&);
#endif

	//~ Begin UMovieSceneSpawnableActorBinding Interface
	virtual bool SupportsBindingCreationFromObject(const UObject* SourceObject) const override;
	virtual UMovieSceneCustomBinding* CreateNewCustomBinding(UObject* SourceObject, UMovieScene& OwnerMovieScene) override;
#if WITH_EDITOR
	virtual FText GetBindingTypePrettyName() const override;
#endif
	//~ End UMovieSceneSpawnableActorBinding Interface

protected:
	
	//~ Begin UMovieSceneSpawnableActorBinding Interface
	virtual int32 GetCustomBindingPriority() const override { return BaseCustomPriority; }
	//~ End UMovieSceneSpawnableActorBinding Interface
};