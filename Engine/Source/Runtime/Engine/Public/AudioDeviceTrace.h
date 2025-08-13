// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Internationalization.h"

// Audio Insights Event Log built-in event types
// actual event list is in AudioDevice.cpp
namespace Audio::Trace::EventLog::ID
{
	// Active Sound : Playing Audio Failures
	extern ENGINE_API const FString PlayFailedNotPlayable;
	extern ENGINE_API const FString PlayFailedOutOfRange;
	extern ENGINE_API const FString PlayFailedDebugFiltered;
	extern ENGINE_API const FString PlayFailedConcurrency;
}
