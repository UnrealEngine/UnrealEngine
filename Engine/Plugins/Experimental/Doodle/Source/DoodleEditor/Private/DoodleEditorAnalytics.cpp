// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorAnalytics.h"
#include "AnalyticsEventAttribute.h"
#include "Containers/UnrealString.h"
#include "EngineAnalytics.h"
#include "IAnalyticsProviderET.h"
#include "UObject/NameTypes.h"

namespace UE::Doodle
{
namespace Analytics
{

void RecordStarted(const FString& InContext)
{
	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.Doodle.Started"), TEXT("Context"), InContext);
	}
}

void RecordShared(FName InShareTargetName, const FString& InContext)
{
	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.Doodle.Shared"), MakeAnalyticsEventAttributeArray(
			TEXT("Target"), InShareTargetName.ToString(),
			TEXT("Context"), InContext));
	}
}

void RecordClearAll(const FString& InContext)
{
	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.Doodle.ClearAll"), TEXT("Context"), InContext);
	}
}

void RecordLoadWorldBookmark()
{
	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.Doodle.LoadWorldBookmark"));
	}
}

} // Analytics
} // UE::Doodle
