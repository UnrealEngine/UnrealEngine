// Copyright Epic Games, Inc. All Rights Reserved.

#include "VisualLogger/VisualLoggerSettings.h"

#if UE_DEBUG_RECORDING_ENABLED
#include "VisualLogger/VisualLogger.h"

void UVisualLoggerSettings::SetUseVerbosityFilterWhenRecording(const bool bEnable)
{
	bUseVerbosityFilterWhenRecording = bEnable;
	FVisualLogger::bUseVerbosityFilterWhenRecording = bUseVerbosityFilterWhenRecording;
}

void UVisualLoggerSettings::ApplySettings() const
{
	FVisualLogger::bUseVerbosityFilterWhenRecording = bUseVerbosityFilterWhenRecording;
}

void UVisualLoggerSettings::PostInitProperties()
{
	Super::PostInitProperties();
	ApplySettings();
}

#if WITH_EDITOR
void UVisualLoggerSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	ApplySettings();
}
#endif // WITH_EDITOR
#endif // UE_DEBUG_RECORDING_ENABLED
