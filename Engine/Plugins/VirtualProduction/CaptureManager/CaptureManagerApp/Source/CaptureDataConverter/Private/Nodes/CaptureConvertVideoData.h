// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/ConvertVideoNode.h"

#include "CaptureDataConverterNodeParams.h"

#include "MediaSample.h"

#include "Async/QueueRunner.h"


class FCaptureConvertVideoData final : 
	public FConvertVideoNode
{
public:

	FCaptureConvertVideoData(const FTakeMetadata::FVideo& InVideo,
							 const FString& InOutputDirectory,
							 const FCaptureConvertDataNodeParams& InParams,
							 const FCaptureConvertVideoOutputParams& InVideoParams);

private:

	virtual FResult Run() override;

	FResult ConvertData();
	FResult CopyData();

	EMediaOrientation ConvertOrientation(FTakeMetadata::FVideo::EOrientation InOrientation) const;

	FCaptureConvertDataNodeParams Params;
	FCaptureConvertVideoOutputParams VideoParams;

	struct FWritingContext
	{
		FWritingContext() 
			: ReadResult(MakeValue())
			, Writer(nullptr)
			, Task(nullptr)
			, TotalDuration(0.0f)
			, DonePromise(nullptr)
		{
		}

		TValueOrError<TUniquePtr<UE::CaptureManager::FMediaTextureSample>, FText> ReadResult;
		class IImageWriter* Writer;
		UE::CaptureManager::FTaskProgress::FTask* Task;

		double TotalDuration;

		TPromise<FResult>* DonePromise;
	};

	void OnWrite(FWritingContext InContext);

	UE::CaptureManager::TQueueRunner<FWritingContext> WritingQueue;
	std::atomic_bool bShouldRun = false;
};