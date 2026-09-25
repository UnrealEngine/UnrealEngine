// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Trace/Config.h"

#ifndef	UE_AUDIO_PROFILERTRACE_ENABLED
	#define UE_AUDIO_PROFILERTRACE_ENABLED (UE_TRACE_ENABLED && !UE_BUILD_SHIPPING)
#endif // UE_AUDIO_PROFILERTRACE_ENABLED
