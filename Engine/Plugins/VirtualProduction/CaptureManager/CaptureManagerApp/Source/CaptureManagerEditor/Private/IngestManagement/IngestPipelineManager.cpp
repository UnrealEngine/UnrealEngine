// Copyright Epic Games, Inc. All Rights Reserved.

#include "IngestPipelineManager.h"

#include "Internationalization/Internationalization.h"

#define LOCTEXT_NAMESPACE "IngestPipelineManager"

namespace UE::CaptureManager
{

FIngestPipelineManager::FIngestPipelineManager()
{
	Pipelines.Emplace(
		LOCTEXT("DefaultPipelineDisplayName","Ingest"),
		LOCTEXT("DefaultPipelineToolTip", "Download, Convert, Create Assets")
	);

	SelectedPipeline = *Pipelines.CreateIterator();
}

const TArray<FPipelineDetails>& FIngestPipelineManager::GetPipelines() const
{
	return Pipelines;
}

TOptional<FPipelineDetails> FIngestPipelineManager::SelectPipelineByDisplayName(const FText& DisplayName)
{
	const FPipelineDetails* Pipeline = Pipelines.FindByPredicate(
		[&DisplayName](const FPipelineDetails& InPipelineDetails)
		{
			return InPipelineDetails.DisplayName.CompareTo(DisplayName) == 0;
		}
	);

	if (Pipeline)
	{
		SelectedPipeline = *Pipeline;
		return SelectedPipeline;
	}

	return TOptional<FPipelineDetails>();
}

const FPipelineDetails& FIngestPipelineManager::GetSelectedPipeline() const
{
	return SelectedPipeline;
}

} // namespace UE::CaptureManager

#undef LOCTEXT_NAMESPACE