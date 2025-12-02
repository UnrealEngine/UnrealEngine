// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/Defines.h"

namespace AutoRTFM
{

template<typename T>
class AUTORTFM_DISABLE_NO_SANITIZE TScopedGuard
{
public:
    TScopedGuard(T& Ref, const T& Value)
        : OldValue(Ref)
        , Ref(Ref)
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

} // namespace AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)
