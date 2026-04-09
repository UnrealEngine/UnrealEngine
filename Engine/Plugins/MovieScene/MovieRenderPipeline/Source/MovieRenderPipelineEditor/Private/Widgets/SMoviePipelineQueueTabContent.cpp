// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SMoviePipelineQueueTabContent.h"
#include "SMoviePipelineNewQueuePanel.h"
#include "SMoviePipelineQueuePanel.h"

// Analytics
#include "EngineAnalytics.h"
#include "Interfaces/IAnalyticsProvider.h"

#define LOCTEXT_NAMESPACE "SMoviePipelineQueueTabContent"

void SMoviePipelineQueueTabContent::Construct(const FArguments& InArgs)
{
	const IConsoleVariable* ShowNewQueueCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("MovieRenderPipeline.ShowNewQueuePanel"));
	const bool bUseNewPanel = ShowNewQueueCvar && (ShowNewQueueCvar->GetInt() != 0);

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
