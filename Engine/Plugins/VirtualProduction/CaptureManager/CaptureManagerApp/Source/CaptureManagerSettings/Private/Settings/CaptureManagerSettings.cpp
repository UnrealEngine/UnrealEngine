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

	NamingTokens = NewObject<UCaptureManagerNamingTokens>(const_cast<UCaptureManagerSettings*>(this),
		UCaptureManagerNamingTokens::StaticClass());
	NamingTokens->CreateDefaultTokens();
}

TObjectPtr<const UCaptureManagerNamingTokens> UCaptureManagerSettings::GetNamingTokens() const
{	
	return NamingTokens;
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