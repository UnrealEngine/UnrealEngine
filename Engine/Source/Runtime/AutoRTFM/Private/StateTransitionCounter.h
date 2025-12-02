// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/Defines.h"

#include <cstdint>

namespace AutoRTFM
{

// A monotonic counter that is incremented every time a transaction changes
// state (open -> closed, closed -> done), etc.
// Reset when the outermost transaction is complete.
struct AUTORTFM_DISABLE_NO_SANITIZE FStateTransitionCounter final
{
	using CounterType = uint64_t;
	uint64_t Value = 0;
	inline void Increment() { Value++; }
	inline void Reset() { Value = 0; }
	inline bool operator == (FStateTransitionCounter Other) const { return Value == Other.Value; }
	inline bool operator <  (FStateTransitionCounter Other) const { return Value < Other.Value; }
	inline bool operator <= (FStateTransitionCounter Other) const { return Value <= Other.Value; }
	inline bool operator >  (FStateTransitionCounter Other) const { return Value > Other.Value; }
	inline bool operator >= (FStateTransitionCounter Other) const { return Value >= Other.Value; }
};

} // namespace AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)
