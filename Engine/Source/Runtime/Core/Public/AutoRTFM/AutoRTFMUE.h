// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace AutoRTFM
{

#if (defined(__AUTORTFM_ENABLED) && __AUTORTFM_ENABLED)
// Initializes AutoRTFM for use by the Unreal Engine.
void InitializeForUE();
#else
inline void InitializeForUE() {}
#endif // (defined(__AUTORTFM_ENABLED) && __AUTORTFM_ENABLED)

}
