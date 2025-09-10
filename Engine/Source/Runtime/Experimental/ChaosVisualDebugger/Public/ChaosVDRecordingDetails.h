// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "ChaosVDRecordingDetails.generated.h"

UENUM()
enum class EChaosVDRecordingMode : uint8
{
	Invalid,
	Live,
	File
};

/** Available transport modes for CVD Trace Data*/
UENUM()
enum class EChaosVDTransportMode : uint8
{
	Invalid,
	/** The data will be traced directly to a file in the local file system */
	FileSystem,
	/** Data will be traced to the selected trace store server */
	TraceServer,
	/** NOT IMPLEMENTED - Data will be traced directly to memory, accessible via sockets */
	Memory,
	/** NOT IMPLEMENTED - Data will be traced via the trace relay system using a custom transport, like normal UE Networking */
	Relay
};

USTRUCT()
struct FChaosVDStartRecordingCommandMessage
{
	GENERATED_BODY()

	UPROPERTY()
	EChaosVDRecordingMode RecordingMode = EChaosVDRecordingMode::Invalid;

	UPROPERTY()
	EChaosVDTransportMode TransportMode = EChaosVDTransportMode::Invalid;
	
	UPROPERTY()
	FString Target;

	UPROPERTY()
	TArray<FString> DataChannelsEnabledOverrideList;
};

USTRUCT()
struct FChaosVDTraceDetails
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid TraceGuid;
	
	UPROPERTY()
	FGuid SessionGuid;

	UPROPERTY()
	FString TraceTarget;

	UPROPERTY()
	bool bIsConnected = false;

	UPROPERTY()
	EChaosVDRecordingMode Mode = EChaosVDRecordingMode::Invalid;

	UPROPERTY()
	EChaosVDTransportMode TransportMode = EChaosVDTransportMode::Invalid;

	UPROPERTY()
	FString ConnectedToAddress;
};