// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/ConvertDepthNode.h"

#include "CaptureDataConverterNodeParams.h"

#include "MediaSample.h"

#include "Async/QueueRunner.h"

class FCaptureConvertDepthData final
	: public FConvertDepthNode
{
public:

	FCaptureConvertDepthData(const FTakeMetadata::FVideo& InDepth,
							 const FString& InOutputDirectory,
							 const FCaptureConvertDataNodeParams& InParams,
							 const FCaptureConvertDepthOutputParams& InDepthParams);

	virtual ~FCaptureConvertDepthData() override;

private:

	virtual FResult Run() override;

	FResult ConvertData();
	FResult CopyData();

	FCaptureConvertDataNodeParams Params;
	FCaptureConvertDepthOutputParams DepthParams;

	struct FWritingContext
	{
		FWritingContext()
			: ReadResult(MakeValue())
			, Writer(nullptr)
			, Task(nullptr)
			, TotalDuration(0)
			, DonePromise(nullptr)
		{
		}

		TValueOrError<TUniquePtr<UE::CaptureManager::FMediaTextureSample>, FText> ReadResult;
		class IImageWriter* Writer;
		UE::CaptureManager::FTaskProgress::FTask* Task;

		TOptional<int32> TotalDuration;

		TPromise<FResult>* DonePromise;
	};

	void OnWrite(FWritingContext InContext);

	UE::CaptureManager::TQueueRunner<FWritingContext> WritingQueue;
	std::atomic_bool bIsDone = false;
	int32 CurrentFrame = 0;
};