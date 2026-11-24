// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterLaunchEditorProjectSettings.h"

#include "DisplayClusterLaunchEditorLog.h"

void UDisplayClusterLaunchEditorProjectSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Persist like the Project Settings window does, so script edits outlive the session
	if (!TryUpdateDefaultConfigFile(FString(), false))
	{
		UE_LOGF(LogDisplayClusterLaunchEditor, Error, "Couldn't save the nDisplay Launch settings to %ls (is it read-only?); the change applies to this session only", *GetDefaultConfigFilename());
	}
}

FString UDisplayClusterLaunchEditorProjectSettings::GetLogCommands() const
{
	const UEnum* VerbosityEnum = StaticEnum<EDisplayClusterLaunchLogVerbosity>();

	TArray<FString> LogCommands;
	for (const FDisplayClusterLaunchLoggingConstruct& LoggingConstruct : Logging)
	{
		if (!LoggingConstruct.Category.IsNone() && VerbosityEnum != nullptr)
		{
			LogCommands.Add(FString::Printf(TEXT("%s %s"),
				*LoggingConstruct.Category.ToString(),
				*VerbosityEnum->GetNameStringByValue(static_cast<int64>(LoggingConstruct.VerbosityLevel))));
		}
	}

	return FString::Join(LogCommands, TEXT(", "));
}
