// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"

namespace AutoRTFM
{

#if UE_AUTORTFM

// Initializes AutoRTFM for use by the Unreal Engine.
UE_AUTORTFM_API void InitializeForUE();

#else

inline void InitializeForUE() {}

#endif

}
