// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogLiveLinkHubCaptureSourceWidgets, Log, All);

namespace UE::CaptureManager
{
bool ValidateCaptureSourceName(const FText& InSourceName, FText& OutErrorMessage);
}
