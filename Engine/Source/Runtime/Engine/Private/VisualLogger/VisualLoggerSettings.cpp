// Copyright Epic Games, Inc. All Rights Reserved.

#include "VisualLogger/VisualLoggerSettings.h"
#include "EngineDefines.h"

#if ENABLE_VISUAL_LOG
#include "VisualLogger/VisualLogger.h"

void UVisualLoggerSettings::PostInitProperties()
{
	Super::PostInitProperties();

	FVisualLogger::bUseVerbosityFilterWhenRecording = bUseVerbosityFilterWhenRecording;
}

#if WITH_EDITOR
void UVisualLoggerSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	static const FName NAME_UseVerbosityFilterWhenRecording = GET_MEMBER_NAME_CHECKED(UVisualLoggerSettings, bUseVerbosityFilterWhenRecording);

	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == NAME_UseVerbosityFilterWhenRecording)
	{
		FVisualLogger::bUseVerbosityFilterWhenRecording = bUseVerbosityFilterWhenRecording;
	}
}
#endif // WITH_EDITOR
#endif // ENABLE_VISUAL_LOG
