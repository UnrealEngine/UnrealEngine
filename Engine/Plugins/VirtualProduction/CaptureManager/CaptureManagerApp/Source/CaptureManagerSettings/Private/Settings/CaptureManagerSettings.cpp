// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/CaptureManagerSettings.h"
#include "Misc/Paths.h"

namespace UE::CaptureManager::Private
{
constexpr FStringView DefaultConversionDirectory = TEXTVIEW("CaptureManagerConversion");
constexpr FStringView DefaultDownloadDirectory = TEXTVIEW("CaptureManagerDownload");
}

void UCaptureManagerSettings::Initialize()
{
	InitializeValuesIfNotSet();
}

void UCaptureManagerSettings::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	InitializeValuesIfNotSet();
}

void UCaptureManagerSettings::InitializeValuesIfNotSet()
{
	using namespace UE::CaptureManager;

	if (DefaultConversionDirectory.Path.IsEmpty())
	{
		DefaultConversionDirectory.Path = FPaths::Combine(FPlatformProcess::UserTempDir(), Private::DefaultConversionDirectory);
	}

	if (DownloadDirectory.Path.IsEmpty())
	{
		DownloadDirectory.Path = FPaths::Combine(FPlatformProcess::UserTempDir(), Private::DefaultDownloadDirectory);
	}
}