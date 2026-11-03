// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Timecode.h"
#include "Templates/Tuple.h"
#include "UObject/Object.h"

#include "NDIMediaTestMetadataListener.generated.h"

class UNDIMediaOutput;

/** Records what UNDIMediaSubsystem::OnMetadataFromReceivers broadcasts, for the NDIMedia automation tests. */
UCLASS(Transient)
class UNDIMediaTestMetadataListener : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void HandleMetadataFromReceivers(UNDIMediaOutput* MediaOutput, const FString& Data, const FTimecode& Timecode)
	{
		Received.Emplace(MediaOutput, Data);
	}

	TArray<TTuple<const UNDIMediaOutput*, FString>> Received;
};
