// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/CaptureManagerSettings.h"
#include "Settings/CaptureManagerTemplateTokens.h"
#include "Misc/Paths.h"

namespace UE::CaptureManager::Private
{
constexpr FStringView DefaultConversionDirectory = TEXTVIEW("CaptureManager/Conversion/{yyyy}{mm}{dd}");
constexpr FStringView DefaultDownloadDirectory = TEXTVIEW("CaptureManager/Download/{yyyy}{mm}{dd}");
}

void UCaptureManagerSettings::Initialize()
{
	InitializeValuesIfNotSet();

	GeneralNamingTokens = NewObject<UCaptureManagerGeneralTokens>(this, UCaptureManagerGeneralTokens::StaticClass());
	GeneralNamingTokens->CreateDefaultTokens();

	VideoEncoderNamingTokens = NewObject<UCaptureManagerVideoEncoderTokens>(this, UCaptureManagerVideoEncoderTokens::StaticClass());
	VideoEncoderNamingTokens->CreateDefaultTokens();

	AudioEncoderNamingTokens = NewObject<UCaptureManagerAudioEncoderTokens>(this, UCaptureManagerAudioEncoderTokens::StaticClass());
	AudioEncoderNamingTokens->CreateDefaultTokens();
}

TObjectPtr<UCaptureManagerGeneralTokens> UCaptureManagerSettings::GetGeneralNamingTokens() const
{	
	return GeneralNamingTokens;
}

TObjectPtr<UCaptureManagerVideoEncoderTokens> UCaptureManagerSettings::GetVideoEncoderNamingTokens() const
{
	return VideoEncoderNamingTokens;
}

TObjectPtr<UCaptureManagerAudioEncoderTokens> UCaptureManagerSettings::GetAudioEncoderNamingTokens() const
{
	return AudioEncoderNamingTokens;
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