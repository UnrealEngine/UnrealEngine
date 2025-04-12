// Copyright Epic Games, Inc.All Rights Reserved.

#pragma once

#include "MetaHumanLiveLinkSourceTypes.h"

#include "Engine/StaticMeshActor.h"

#include "ILiveLinkClient.h"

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

	FLiveLinkSubjectKey SubjectKey;

	void HandleSubjectsChanged(FLiveLinkSubjectKey = FLiveLinkSubjectKey(), ELiveLinkSubjectState = ELiveLinkSubjectState());

	FDelegateHandle OnStaticDataAddedHandler;
	FDelegateHandle OnFrameDataAddedHandler;
	void HandleStaticDataAdded(FLiveLinkSubjectKey InSubjectKey, TSubclassOf<ULiveLinkRole> InSubjectRole, const FLiveLinkStaticDataStruct& InStaticData);
	void HandleFrameDataAdded(FLiveLinkSubjectKey InSubjectKey, TSubclassOf<ULiveLinkRole> InSubjectRole, const FLiveLinkFrameDataStruct& InFrameData);

	double TimestampsPrintTime = 0;
	TMap<FName, TArray<double>> TimestampValues;
	FCriticalSection TimestampValuesMutex;
};
