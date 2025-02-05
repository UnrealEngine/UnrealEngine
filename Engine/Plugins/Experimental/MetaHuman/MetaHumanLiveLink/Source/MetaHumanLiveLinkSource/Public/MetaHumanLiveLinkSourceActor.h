// Copyright Epic Games, Inc.All Rights Reserved.

#pragma once

#include "MetaHumanLiveLinkSourceTypes.h"

#include "Engine/StaticMeshActor.h"
#include "Sound/SoundWaveProcedural.h"
#include "Components/AudioComponent.h"

#include "MetaHumanLiveLinkSourceActor.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMetaHumanLiveLinkSourceActor, Log, All);



UCLASS()
class METAHUMANLIVELINKSOURCE_API AMetaHumanLiveLinkSourceActor : public AStaticMeshActor
{
	GENERATED_BODY()

public:

	AMetaHumanLiveLinkSourceActor();

	//~Begin UObject interface
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif  // WITH_EDITOR	
	//~End UObject interface

	UPROPERTY(EditAnywhere, Category = "Live Link")
	FLiveLinkSubjectName SubjectName;

private:

	UPROPERTY(Transient)
	TObjectPtr<USoundWaveProcedural> SoundWave = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> AudioComponent = nullptr;

	int32 AudioDelayDataSize = 0;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> VideoTexture = nullptr;

	FLiveLinkSubjectKey SubjectKey;

	void HandleSubjectsChanged();

	FDelegateHandle OnStaticDataAddedHandler;
	FDelegateHandle OnFrameDataAddedHandler;
	void HandleStaticDataAdded(FLiveLinkSubjectKey InSubjectKey, TSubclassOf<ULiveLinkRole> InSubjectRole, const FLiveLinkStaticDataStruct& InStaticData);
	void HandleFrameDataAdded(FLiveLinkSubjectKey InSubjectKey, TSubclassOf<ULiveLinkRole> InSubjectRole, const FLiveLinkFrameDataStruct& InFrameData);
};
