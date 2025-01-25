// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"



class METAHUMANCORETECH_API FMetaHumanRealtimeSmoothing
{

public:

	FMetaHumanRealtimeSmoothing(const TMap<FName, uint8>& InPropertyFrames);

	static TMap<FName, uint8> GetDefaultPropertyFrames();

	bool ProcessFrame(const TArray<FName>& InPropertyNames, TArray<float>& InOutFrame);

private:

	static constexpr uint8 DefaultFrameCount = 1;
	static TMap<FName, uint8> DefaultRawControlFrames;

	uint8 MaxBufferSize = 1;
	TArray<TArray<float>> Buffer;
	TMap<FName, uint8> PropertyFrames;
};
