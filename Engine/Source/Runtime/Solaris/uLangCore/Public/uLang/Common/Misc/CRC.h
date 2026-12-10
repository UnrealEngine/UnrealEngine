// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "uLang/Common/Common.h"

namespace uLang
{

/// Helper class for computing a 32 bit CRC
/// We are using the CRC-32 polynomial 0x04c11db7 as used by zip, PHP etc.,
/// but are using a bit reversed which saves one bit shift
class CCRC32
{
public:

    /// Generate CRC32 from a string of bytes
    /// You can compute the CRC of two concatenated strings by computing the CRC of the first string,
    /// then passing the result into the PrevCRC argument when computing the CRC of the second string
    static uint32_t Generate(const uint8_t * Begin, const uint8_t * End, uint32_t PrevCRC = 0)
    {
        const uint32_t* Table = _Table;
        uint32_t CRC = PrevCRC;
        while (Begin < End)
        {
            CRC = (CRC >> 8) ^ Table[(CRC ^ *Begin++) & 0xff];
        }
        return CRC;
    }

private:

    ULANGCORE_API static const uint32_t* _Table;
};

} // namespace uLang