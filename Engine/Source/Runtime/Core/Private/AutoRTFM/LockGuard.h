// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

namespace AutoRTFM
{

template<typename TLockType>
class TLockGuard
{
public:
    TLockGuard(TLockType& Lock)
        : Lock(Lock)
    {
        Lock.Lock();
    }

    ~TLockGuard()
    {
        Lock.Unlock();
    }

private:
    TLockType& Lock;
};

} // namespace AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)
