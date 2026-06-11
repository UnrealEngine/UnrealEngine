// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__epic_clang__) && __epic_clang__)

#include "Utils.h"

namespace AutoRTFM
{

template <typename T>
class AUTORTFM_INTERNAL TScopedGuard
{
public:
	TScopedGuard(T& Ref, const T& Value) : OldValue(Ref), Ref(Ref)
	{
		Ref = Value;
	}

	~TScopedGuard()
	{
		Ref = OldValue;
	}

private:
	T OldValue;
	T& Ref;
};

}  // namespace AutoRTFM

#endif  // (defined(__epic_clang__) && __epic_clang__)
