// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkOverNDisplaySettings.h"

#include "LiveLinkOverNDisplayPrivate.h"
#include "Misc/CommandLine.h"


ULiveLinkOverNDisplaySettings::ULiveLinkOverNDisplaySettings()
{
	FString BoolValue;
	const bool bIsFoundOnCommandLine = FParse::Value(FCommandLine::Get(), TEXT("-EnableLiveLinkOverNDisplay="), BoolValue);

	if (bIsFoundOnCommandLine)
	{
		UE_LOGF(LogLiveLinkOverNDisplay, Log, "Overriding LiveLinkOverNDisplay enable flag from command line with value '%ls'", *BoolValue);
		bIsEnabledFromCommandLine = BoolValue.ToBool();
	}
}

#if WITH_EDITOR
void ULiveLinkOverNDisplaySettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// The Settings window saves on its own; script edits only reach the ini through this
	SaveConfig();
}
#endif
