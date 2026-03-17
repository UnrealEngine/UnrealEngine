// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SMoviePipelineQueueTabContent.h"
#include "SMoviePipelineNewQueuePanel.h"
#include "SMoviePipelineQueuePanel.h"

// Analytics
#include "EngineAnalytics.h"
#include "Interfaces/IAnalyticsProvider.h"

#define LOCTEXT_NAMESPACE "SMoviePipelineQueueTabContent"

static TAutoConsoleVariable<int32> CVarMovieRenderPipelineShowNewQueuePanel(
	TEXT("MovieRenderPipeline.ShowNewQueuePanel"),
	0,
	TEXT("When set to 1, the Movie Render Queue tab uses the new queue panel.\n")
	TEXT("When set to 0 (default), the original queue panel is used.\n")
	TEXT("Changes take effect the next time the queue tab is opened."),
	ECVF_Default);

void SMoviePipelineQueueTabContent::Construct(const FArguments& InArgs)
{
	const bool bUseNewPanel = (CVarMovieRenderPipelineShowNewQueuePanel.GetValueOnGameThread() != 0);

	if (bUseNewPanel)
	{
		ChildSlot
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				SAssignNew(WeakNewPanel, SMoviePipelineNewQueuePanel)
			];
	}
	else
	{
		ChildSlot
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				SAssignNew(WeakPanel, SMoviePipelineQueuePanel)
			];
	}

	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("MoviePipeline.QueueTabOpened"));
	}
}



#undef LOCTEXT_NAMESPACE // SMoviePipelineQueueTabContent
