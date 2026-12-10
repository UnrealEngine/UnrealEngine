// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"

// Native diagnostics for the telemetry system itself. User-facing Verse output goes to LogVerse instead.
VERSETELEMETRY_API DECLARE_LOG_CATEGORY_EXTERN(LogVerseTelemetry, Log, All);
