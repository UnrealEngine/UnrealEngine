// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/DelegateCombinations.h"
#include "Engine/DeveloperSettings.h"

#include "SignalFlowSettings.generated.h"

#define LOCTEXT_NAMESPACE "AudioInsights"

USTRUCT()
struct FSignalFlowSettings
{
	GENERATED_BODY()

	/** Toggles between horizontally/vertically orienting the Signal Flow graph. */
	UPROPERTY(EditAnywhere, config, Category = SignalFlow)
	bool bHorizontalFlow = true;

#if WITH_EDITOR
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnReadSignalFlowSettings, const FSignalFlowSettings&);
	static AUDIOINSIGHTS_API FOnReadSignalFlowSettings OnReadSettings;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnWriteSignalFlowSettings, FSignalFlowSettings&);
	static AUDIOINSIGHTS_API FOnWriteSignalFlowSettings OnWriteSettings;

	DECLARE_MULTICAST_DELEGATE(FOnRequestReadSignalFlowSettings);
	static AUDIOINSIGHTS_API FOnRequestReadSignalFlowSettings OnRequestReadSettings;

	DECLARE_MULTICAST_DELEGATE(FOnRequestWriteSignalFlowSettings);
	static AUDIOINSIGHTS_API FOnRequestWriteSignalFlowSettings OnRequestWriteSettings;
#endif // WITH_EDITOR
};

#undef LOCTEXT_NAMESPACE