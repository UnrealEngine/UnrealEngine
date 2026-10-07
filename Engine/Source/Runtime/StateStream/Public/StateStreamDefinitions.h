// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateStreamMath.h"

// TODO: A struct with multiple times (wall, game, etc)
#if !defined(UE_STATESTREAM_TIME_TYPE)
#define UE_STATESTREAM_TIME_TYPE double
#endif

using StateStreamTime = UE_STATESTREAM_TIME_TYPE;
