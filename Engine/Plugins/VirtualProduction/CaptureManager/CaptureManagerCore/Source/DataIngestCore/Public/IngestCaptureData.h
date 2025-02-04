// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/ValueOrError.h"
#include "Containers/UnrealString.h"

/** Capture archive data object for import into UE. */
struct DATAINGESTCORE_API FIngestCaptureData
{
	/** Expected extension for capture archive files. */
	static const FString Extension;

	/** Video/image sequence information. */
	struct FVideo
	{
		FString UserId;
		FString Path;
		
		TOptional<float> FrameRate;
		TOptional<uint32> FrameWidth;
		TOptional<uint32> FrameHeight;

		TArray<uint32> DroppedFrames;

		TOptional<FString> TimecodeStart;
	};

	/** Audio info. */
	struct FAudio
	{
		FString UserId;
		FString Path;

		TOptional<FString> TimecodeStart;
		TOptional<float> TimecodeRate;
	};

	/** Calibration info. */
	struct FCalibration
	{
		FString UserId;
		FString Path;
	};

	/** Archive format version. */
	uint32 Version = 1;
	FString DeviceModel;
	FString Slate;
	uint32 TakeNumber;
	
	TArray<FVideo> Videos;
	TArray<FVideo> Depths;
	TArray<FAudio> Audios;
	TArray<FCalibration> Calibrations;
};

namespace UE::CaptureManager::IngestCaptureData
{

/** Parse input file into capture archive data object. */
using FParseResult = TValueOrError<FIngestCaptureData, FText>;
DATAINGESTCORE_API FParseResult ParseFile(const FString& InFilePath);

/** Serialise capture archive data object to file. */
DATAINGESTCORE_API TOptional<FText> Serialize(const FString& InFilePath, const FString& InFileName, const FIngestCaptureData& InIngestCaptureData);

}