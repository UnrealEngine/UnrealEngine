// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanSmoothingPreProcessor.h"

#include "MetaHumanLiveLinkSourceTypes.h"

UMetaHumanSmoothingPreProcessor::FMetaHumanSmoothingPreProcessorWorker::FMetaHumanSmoothingPreProcessorWorker(const TMap<FName, uint8>& InPropertyFrames)
	: FMetaHumanRealtimeSmoothing(InPropertyFrames)
{
}

TSubclassOf<ULiveLinkRole> UMetaHumanSmoothingPreProcessor::FMetaHumanSmoothingPreProcessorWorker::GetRole() const
{
	return UMetaHumanLiveLinkSourceRole::StaticClass();
}

bool UMetaHumanSmoothingPreProcessor::FMetaHumanSmoothingPreProcessorWorker::PreProcessFrame(const FLiveLinkStaticDataStruct& InStaticData, FLiveLinkFrameDataStruct& InOutFrame)
{
	const FMetaHumanLiveLinkSourceStaticData& MetaHumanStaticData = *InStaticData.Cast<FMetaHumanLiveLinkSourceStaticData>();
	FMetaHumanLiveLinkSourceFrameData& MetaHumanFrameData = *InOutFrame.Cast<FMetaHumanLiveLinkSourceFrameData>();

	return ProcessFrame(MetaHumanStaticData.PropertyNames, MetaHumanFrameData.PropertyValues);
}

UMetaHumanSmoothingPreProcessor::UMetaHumanSmoothingPreProcessor()
{
	PropertyFrames = FMetaHumanRealtimeSmoothing::GetDefaultPropertyFrames();
}

#if WITH_EDITOR

void UMetaHumanSmoothingPreProcessor::PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Worker.Reset();
	Super::PostEditChangeChainProperty(PropertyChangedEvent);
}

#endif //WITH_EDITOR

TSubclassOf<ULiveLinkRole> UMetaHumanSmoothingPreProcessor::GetRole() const
{
	return UMetaHumanLiveLinkSourceRole::StaticClass();
}

ULiveLinkFramePreProcessor::FWorkerSharedPtr UMetaHumanSmoothingPreProcessor::FetchWorker()
{
	if (!Worker.IsValid())
	{
		Worker = MakeShared<FMetaHumanSmoothingPreProcessorWorker>(PropertyFrames);
	}

	return Worker;
}
