// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Clients/LiveLinkHubUEClientInfo.h"
#include "CoreTypes.h"
#include "LiveLinkHubMessages.h"
#include "LiveLinkPresetTypes.h"
#include "LiveLinkHubSessionExtraData.h"
#include "Misc/Guid.h"

#include "LiveLinkHubSessionData.generated.h"


/** Live link hub session data that can be saved to disk. */
UCLASS()
class ULiveLinkHubSessionData : public UObject
{
public:
	GENERATED_BODY()

	ULiveLinkHubSessionData()
	{
		RecordingSessionName = TEXT("DefaultSession");
		RecordingTakeNumber = 1;
	}

	/** Live link hub sources. */
	UPROPERTY()
	TArray<FLiveLinkSourcePreset> Sources;

	/** Live link hub subjects. */
	UPROPERTY()
	TArray<FLiveLinkSubjectPreset> Subjects;

	/** Live link hub client info. */
	UPROPERTY()
	TArray<FLiveLinkHubUEClientInfo> Clients;

	/** Timecode settings for the Live Link Hub. */
	UPROPERTY()
	FLiveLinkHubTimecodeSettings TimecodeSettings;

	/** Frame Lock settings for the Live Link Hub. */
	UPROPERTY()
	FLiveLinkHubCustomTimeStepSettings CustomTimeStepSettings;

	/** Recording metadata - session name */
	UPROPERTY()
	FString RecordingSessionName;

	/** Recording metadata - slate name */
	UPROPERTY()
	FString RecordingSlateName;

	/** Recording metadata - take number */
	UPROPERTY()
	int32 RecordingTakeNumber;

	/** Whether the hub should be used as a timecode source for connected clients. */
	UPROPERTY()
	bool bUseLiveLinkHubAsTimecodeSource = false;

	/** Whether the hub should be used as a CustomTimeStep source for connected clients. */
	UPROPERTY()
	bool bUseLiveLinkHubAsCustomTimeStepSource = false;

	/** If the hub should be a hub or a spoke. Hubs can only connect to UE instances, while spokes can connect to other hubs. */
	UPROPERTY()
	ELiveLinkTopologyMode TopologyMode = ELiveLinkTopologyMode::Hub;

	/** Generic / extensible storage for additional fields to be serialized with the session. */
	UPROPERTY(Instanced) // Instanced so that the contained types are serialized inline.
	TMap<TSubclassOf<ULiveLinkHubSessionExtraData>, TObjectPtr<ULiveLinkHubSessionExtraData>> ExtraDatas;

public:
	ULiveLinkHubSessionExtraData* GetExtraData(TSubclassOf<ULiveLinkHubSessionExtraData> InExtraDataClass)
	{
		if (TObjectPtr<ULiveLinkHubSessionExtraData>* MaybeData = ExtraDatas.Find(InExtraDataClass))
		{
			check(*MaybeData);
			return *MaybeData;
		}

		return nullptr;
	}

	ULiveLinkHubSessionExtraData* GetOrCreateExtraData(TSubclassOf<ULiveLinkHubSessionExtraData> InExtraDataClass)
	{
		if (ULiveLinkHubSessionExtraData* ExistingData = GetExtraData(InExtraDataClass))
		{
			return ExistingData;
		}

		ULiveLinkHubSessionExtraData* NewData = NewObject<ULiveLinkHubSessionExtraData>(this, *InExtraDataClass);
		ExtraDatas.Add(InExtraDataClass, NewData);
		return NewData;
	}
};
