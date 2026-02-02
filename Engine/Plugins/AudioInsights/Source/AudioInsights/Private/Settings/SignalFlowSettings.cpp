// Copyright Epic Games, Inc. All Rights Reserved.
#include "Settings/SignalFlowSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SignalFlowSettings)

#if WITH_EDITOR

FSignalFlowSettings::FOnReadSignalFlowSettings FSignalFlowSettings::OnReadSettings;
FSignalFlowSettings::FOnWriteSignalFlowSettings FSignalFlowSettings::OnWriteSettings;
FSignalFlowSettings::FOnRequestReadSignalFlowSettings FSignalFlowSettings::OnRequestReadSettings;
FSignalFlowSettings::FOnRequestWriteSignalFlowSettings FSignalFlowSettings::OnRequestWriteSettings;

#endif // WITH_EDITOR
