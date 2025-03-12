// Copyright Epic Games, Inc. All Rights Reserved.

#include "UIngestJobSettings.h"

#include "Misc/Paths.h"

#include "Settings/CaptureManagerSettings.h"

#define LOCTEXT_NAMESPACE "UIngestJobSettings"

UIngestJobSettingsBase::UIngestJobSettingsBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UDefaultJobPreset::UDefaultJobPreset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	DisplayName = LOCTEXT("DefaultText", "Default");
	DownloadFolder = GetDefault<UCaptureManagerSettings>()->DownloadDirectory;
	LocalWorkFolder = GetDefault<UCaptureManagerSettings>()->DefaultConversionDirectory;
	ImageFormat = EOutputImageFormat::JPEG;
	ImageFileNamePrefix = TEXT("frame");
	ImagePixelFormat = EImagePixelFormat::U8_BGRA;
	ImageRotation = EImageRotation::None;
	AudioFormat = EAudioFormat::WAV;
	AudioFileNamePrefix = TEXT("audio");
}

void UDefaultJobPreset::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	if (LocalWorkFolder.Path.IsEmpty())
	{
		LocalWorkFolder = GetDefault<UCaptureManagerSettings>()->DefaultConversionDirectory;
	}

	if (DownloadFolder.Path.IsEmpty())
	{
		DownloadFolder = GetDefault<UCaptureManagerSettings>()->DownloadDirectory;
	}
}

#undef LOCTEXT_NAMESPACE
